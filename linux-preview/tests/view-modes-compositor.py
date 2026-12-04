#!/usr/bin/env python3
"""Compositor-level verification of the window display modes on real private
KWin instances — X11 (Xvfb + kwin_x11) and headless Wayland (kwin_wayland
--virtual). The editor never observes itself: the X11 measurement reads
_NET_WM_STATE with xprop, the Wayland measurement uses the KWin scripting
interface exactly like the external acceptance observer (test-only, no
scripts are ever installed into the product or the user session). System KWin
and user settings are untouched: private server, private dbus, private
runtime dir."""
import json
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

sys.path.insert(0, str(Path(__file__).resolve().parent))
import private_desktop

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


def start_dbus(env, root=None):
    # private_desktop.start_bus resolves the real daemon binary (inside the
    # desktop boundary the PATH name is the validating wrapper, which rightly
    # refuses to spawn buses), uses a socket path unique per run and a config
    # without service directories, so nothing can activate portal/secret/gvfs
    # services through it. The python-side pid is the daemon itself (--nofork).
    # The socket directory is owned by this scenario: a short private npdbus-
    # dir in /tmp, returned for the teardown to release by its exact path —
    # sequential buses never share it, so their socket paths always differ.
    sockdir = Path(tempfile.mkdtemp(prefix="npdbus-", dir="/tmp"))
    sockdir.chmod(0o700)
    try:
        proc, address = private_desktop.start_bus(env, Path(root) if root else Path.cwd(), runtime=sockdir)
    except Exception:
        private_desktop.release(sockdir)
        raise
    return proc, address, proc.pid, sockdir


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
  var x = "?", y = "?";
  try { w = c.frameGeometry.width; h = c.frameGeometry.height; x = c.frameGeometry.x; y = c.frameGeometry.y; } catch (e) {}
  var pid = "?";
  try { pid = c.pid; } catch (e) {}
  print("VMOBS pid=" + pid + " keepAbove=" + keepAbove + " fullScreen=" + fullScreen + " x=" + x + " y=" + y + " w=" + w + " h=" + h + " caption=" + caption);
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
    ack = root / f"ack-{stage}-{'wl' if env.get('QT_QPA_PLATFORM') == 'wayland' else 'x11'}"
    if ack.exists():
        ack.unlink()
    env = dict(env, LD_PRELOAD=probe.name, LD_LIBRARY_PATH=str(root), PREVIEW_VM_STAGE=stage, NPP_UI_LANGUAGE="english",
               PREVIEW_VM_ACK=str(ack), PREVIEW_VM_ROOT=str(root),
               PREVIEW_VM_BUTTON="auto" if env.get("QT_QPA_PLATFORM") == "wayland" else "physical",
               HOME=str(home), XDG_CONFIG_HOME=str(home / "xdg-config"),
               XDG_DATA_HOME=str(home / "xdg-data"), XDG_CACHE_HOME=str(home / "xdg-cache"))
    import shutil as _shutil
    logdir = os.environ.get("VM_LOGDIR")
    if os.environ.get("VM_LOGDIR"):
        platform_tag = "wl" if env.get("QT_QPA_PLATFORM") == "wayland" else "x11"
        log = open(os.path.join(os.environ["VM_LOGDIR"], f"editor-{platform_tag}-{stage}.log"), "wb")
    else:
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


def xtst_press(display, *keysyms):
    """Real physical key input through XTestFakeKeyEvent of libXtst — exactly
    what the keyboard produces, keycodes resolved for the first keysym group
    with no phantom modifier (xdotool key proved to add Alt on this machine).
    In Wayland the display is the OUTER X server hosting the nested KWin —
    never the client's own Xwayland."""
    from ctypes import CDLL, c_char_p, c_int, c_uint, c_ulong, c_void_p
    x11 = CDLL("libX11.so.6")
    xtstlib = CDLL("libXtst.so.6")
    x11.XOpenDisplay.argtypes = [c_char_p]
    x11.XOpenDisplay.restype = c_void_p
    x11.XStringToKeysym.argtypes = [c_char_p]
    x11.XStringToKeysym.restype = c_ulong
    x11.XKeysymToKeycode.argtypes = [c_void_p, c_ulong]
    x11.XKeysymToKeycode.restype = c_uint
    xtstlib.XTestFakeKeyEvent.argtypes = [c_void_p, c_uint, c_int, c_ulong]
    xtstlib.XTestFakeKeyEvent.restype = c_int
    x11.XSync.argtypes = [c_void_p, c_int]
    x11.XSync.restype = c_int
    x11.XCloseDisplay.argtypes = [c_void_p]
    x11.XCloseDisplay.restype = c_int
    connection = x11.XOpenDisplay(display.encode())
    if not connection:
        raise RuntimeError("cannot open " + display)
    try:
        codes = [x11.XKeysymToKeycode(connection, x11.XStringToKeysym(k.encode())) for k in keysyms]
        if not codes or not all(codes):
            raise RuntimeError("no keycodes for " + str(keysyms))
        for pressed, group in ((1, codes), (0, list(reversed(codes)))):
            for code in group:
                xtstlib.XTestFakeKeyEvent(connection, code, pressed, 0)
                x11.XSync(connection, 0)
                time.sleep(0.03)
    finally:
        x11.XCloseDisplay(connection)


def frame_decoration(env):
    """Positive proof in BOTH directions through _MOTIF_WM_HINTS of the real
    window: the decorations field is explicitly nonzero while KWin frames the
    window (0x7e measured) and explicitly zero once the frame is dropped —
    never inferred from an absent _NET_FRAME_EXTENTS, which KWin simply does
    not write for a frameless client. Returns None only when the window or
    the property itself is missing, i.e. truly no evidence."""
    active = subprocess.run(["xprop", "-root", "_NET_ACTIVE_WINDOW"], env=env,
                            capture_output=True, text=True, timeout=5).stdout
    m = re.search(r"window id # (0x[0-9a-fA-F]+)", active)
    if not m or m.group(1) == "0x0":
        return None
    out = subprocess.run(["xprop", "-id", m.group(1), "_MOTIF_WM_HINTS"], env=env,
                         capture_output=True, text=True, timeout=5).stdout
    nums = re.findall(r"0x[0-9a-fA-F]+", out.split("=", 1)[-1]) if "=" in out else []
    if len(nums) < 3:
        return None
    return int(nums[2], 16)  # the decorations field: nonzero framed, zero bare


def window_geometry(env):
    found = subprocess.run(["xdotool", "search", "--name", "vm-"], env=env,
                           capture_output=True, text=True, timeout=5).stdout.split()
    if not found:
        return None
    out = subprocess.run(["xdotool", "getwindowgeometry", found[-1]], env=env,
                         capture_output=True, text=True, timeout=5).stdout
    pos = re.search(r"Position: (-?\d+),(-?\d+)", out)
    size = re.search(r"Geometry: (\d+)x(\d+)", out)
    if not pos or not size:
        return None
    return (int(pos.group(1)), int(pos.group(2)), int(size.group(1)), int(size.group(2)))


def activate_editor(env, needle="vm-"):
    """XTest keys go to the focused window only — activate ours first,
    exactly what a user clicking the window causes."""
    found = subprocess.run(["xdotool", "search", "--name", needle], env=env,
                           capture_output=True, text=True, timeout=5).stdout.split()
    if not found:
        return False
    subprocess.run(["xdotool", "windowactivate", "--sync", found[-1]], env=env, capture_output=True, timeout=5)
    time.sleep(0.4)
    return True


def window_ids_for_pid(env, pid, name=None):
    # xdotool --pid alone returns EVERY window of the process — override-redirect
    # menus, tooltips, invisible helpers — and the first id is not necessarily
    # the editor window. Pinning or measuring that helper proves nothing: the
    # caption filter keeps exactly the real top-level editor window.
    args = ["xdotool", "search", "--pid", str(pid)]
    if name:
        # xdotool --name is a REGEX search: the bracketed stage tags are
        # character classes unescaped, so the literal tag must be escaped.
        args += ["--name", re.escape(name)]
    out = subprocess.run(args, env=env, capture_output=True, text=True, timeout=5).stdout.split()
    if not out and name:
        out = subprocess.run(["xdotool", "search", "--pid", str(pid)], env=env,
                             capture_output=True, text=True, timeout=5).stdout.split()
    return out


def xprop_state_for(env, wid):
    # State of exactly this window — never the focus lottery of the active
    # window. Re-created surfaces are found again through the pid each time.
    if not wid:
        return None
    out = subprocess.run(["xprop", "-id", str(wid), "_NET_WM_STATE"], env=env,
                         capture_output=True, text=True, timeout=5).stdout
    return out if "_NET_WM_STATE" in out else None


def xprop_state_pid(env, pid, name=None):
    ids = window_ids_for_pid(env, pid, name)
    if not ids:
        return None
    return xprop_state_for(env, ids[0])


def geometry_pid(env, pid):
    ids = window_ids_for_pid(env, pid)
    if not ids:
        return None
    out = subprocess.run(["xdotool", "getwindowgeometry", ids[0]], env=env,
                         capture_output=True, text=True, timeout=5).stdout
    m = re.search(r"Geometry: (\d+)x(\d+)", out)
    return (int(m.group(1)), int(m.group(2))) if m else None



def frame_rect_x11(env, pid):
    # The honest frame rect of the window: xdotool reports the client area
    # position/size, xprop _NET_FRAME_EXTENTS the decoration thickness —
    # together they reconstruct the frame the user actually sees. Reading
    # only the drawable size hides the off-by-decoration shift entirely.
    ids = window_ids_for_pid(env, pid)
    if not ids:
        return None
    out = subprocess.run(["xdotool", "getwindowgeometry", ids[0]], env=env,
                         capture_output=True, text=True, timeout=5).stdout
    pos = re.search(r"Position: (-?\d+),(-?\d+)", out)
    size = re.search(r"Geometry: (\d+)x(\d+)", out)
    if not pos or not size:
        return None
    cx, cy, cw, ch = int(pos.group(1)), int(pos.group(2)), int(size.group(1)), int(size.group(2))
    left = right = top = bottom = 0
    ext = subprocess.run(["xprop", "-id", ids[0], "_NET_FRAME_EXTENTS"], env=env,
                         capture_output=True, text=True, timeout=5).stdout
    m = re.search(r"_NET_FRAME_EXTENTS\(CARDINAL\) = (\d+), (\d+), (\d+), (\d+)", ext)
    if m:
        left, right, top, bottom = (int(m.group(i)) for i in (1, 2, 3, 4))
    return {"frame": (cx - left, cy - top, cw + left + right, ch + top + bottom),
            "client": (cx, cy, cw, ch)}


def kwin_unload(env, names):
    for name in names:
        subprocess.run(["qdbus", "org.kde.KWin", "/Scripting", "org.kde.kwin.Scripting.unloadScript",
                        name], env=env, capture_output=True, timeout=8)


def kwin_unpin_script(root, tag):
    # One-shot absolute UNPIN by the compositor itself — the exact counterpart
    # of the system menu removing the pin. No windowAdded hook: the pin must
    # NOT come back by itself on a re-created surface.
    js = ("(function(){var cs=workspace.clientList?workspace.clientList():workspace.windowList();"
          "for(var i=0;i<cs.length;i++){var c=cs[i];"
          "if(c.caption.indexOf('[" + tag + "]')>=0){c.keepAbove=false;print('VMUNPIN '+c.caption);}}})();\n")
    path = root / ("vm-unpin-%s.js" % tag)
    path.write_text(js)
    return path


def kwin_pin_script(root, tag):
    # The compositor pins the window itself — exactly what its own system menu
    # does, immune to the focus/activation lottery of foreign client messages.
    # New windows are covered by the windowAdded hook: a one-shot scan fired
    # before the window exists would silently pin nothing.
    js = ("(function(){function pin(c){try{if(c.caption.indexOf('[" + tag + "]')>=0){c.keepAbove=true;"
          "print('VMPIN pinned '+c.caption);}}catch(e){}}"
          "function scan(){var cs=workspace.clientList?workspace.clientList():workspace.windowList();"
          "for(var i=0;i<cs.length;i++)pin(cs[i]);}"
          "scan();"
          "if(workspace.windowAdded)workspace.windowAdded.connect(pin);})();\n")
    path = root / ("vm-pin-%s.js" % tag)
    path.write_text(js)
    return path


def kwin_pin_apply(env, script_path, name):
    subprocess.run(["qdbus", "org.kde.KWin", "/Scripting", "org.kde.kwin.Scripting.loadScript",
                    str(script_path), name], env=env, capture_output=True, timeout=8)
    subprocess.run(["qdbus", "org.kde.KWin", "/Scripting", "org.kde.kwin.Scripting.start"],
                   env=env, capture_output=True, timeout=8)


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


def scenario_x11(root, env, probe, pinbin):
    print("== X11: Xvfb + private kwin_x11 ==", flush=True)
    env = dict(env, QT_QPA_PLATFORM="xcb")
    # Xvfb is a long-running server: a `with Popen(...)` block would hang in
    # waitpid forever on scope exit because nothing ever terminates it (the
    # exact bug observed as a stuck do_wait after the X11 checks). Lifecycle
    # is therefore fully explicit: children die in reverse startup order in
    # `finally`, including partial-startup failure paths.
    display = None
    dbus = None
    dbus_sockdir = None
    kwin = None
    editors = []
    log = (root / "xvfb.log").open("w+b")
    try:
        display = private_desktop.spawn(
            [XVFB_BIN, "-displayfd", "1", "-screen", "0", "1280x800x24", "-nolisten", "tcp", "-noreset"],
            stdout=subprocess.PIPE, stderr=log, env=env)
        number = display.stdout.readline().strip() if select.select([display.stdout], [], [], 10)[0] else b""
        if private_desktop.valid_display_number(number) is None:
            raise RuntimeError("private Xvfb did not yield a usable nonzero display")
        env["DISPLAY"] = ":" + number.decode()
        if env["DISPLAY"] in (":0", ":0.0"):
            raise RuntimeError("refusing zero X display target")
        dbus, address, dbus_pid, dbus_sockdir = start_dbus(env, root)
        env["DBUS_SESSION_BUS_ADDRESS"] = address
        kwin_log = (root / "kwin-x11.log").open("wb")
        env.update(LIBGL_ALWAYS_SOFTWARE="1", GALLIUM_DRIVER="llvmpipe", NO_AT_BRIDGE="1")
        kwin = private_desktop.spawn(["kwin_x11", "--no-kactivities"], env=env, stdout=kwin_log, stderr=subprocess.STDOUT)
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
            decoration_live = frame_decoration(env) if stage == "postit" else None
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
            if stage == "postit":
                check("x11 postit: decorations removed like the original WS_POPUP",
                      decoration_live == 0, f"motif decorations {decoration_live}")

        # --- real physical keyboard input through the X server itself: ---
        # xdotool XTEST key events are exactly what a user's keyboard produces.
        # QAction::trigger inside the probe would prove nothing about input.
        editor, elog = run_editor(env, "physical", root, probe)
        editors.append(editor)
        time.sleep(3)
        # XTEST keys go to the focused window only: activate ours explicitly
        # first — focus-follows-mouse would otherwise leave the keys nowhere.
        found = subprocess.run(["xdotool", "search", "--name", "vm-physical"], env=env,
                               capture_output=True, text=True, timeout=5).stdout.split()
        if found:
            subprocess.run(["xdotool", "windowactivate", "--sync", found[0]], env=env, capture_output=True, timeout=5)
            subprocess.run(["xdotool", "windowfocus", "--sync", found[0]], env=env, capture_output=True, timeout=5)
            time.sleep(0.5)
        disp = env.get("DISPLAY", ":99")
        # --- real physical keyboard input through XTest of the X server: ---
        # libXtst key events are exactly what a keyboard produces; xdotool was
        # proven to smuggle Alt in (the "Alt+F11" mystery), so it is not used
        # for keys. QAction::trigger inside the probe proves nothing here.
        editor, elog = run_editor(env, "physical", root, probe)
        editors.append(editor)
        time.sleep(3)
        # XTEST keys go to the focused window only: activate ours explicitly
        # first — focus-follows-mouse would otherwise leave the keys nowhere.
        activate_editor(env, "vm-physical")
        xtst_press(disp, "F11")
        state, matched = await_state(lambda: xprop_state(env), "_NET_WM_STATE_FULLSCREEN")
        check("x11 physical F11: fullscreen entered through real key input", matched,
              (state or "no xprop").strip()[:110])
        xtst_press(disp, "F11")
        deadline = time.monotonic() + 8
        cleared = False
        while time.monotonic() < deadline:
            out = xprop_state(env) or ""
            if "_NET_WM_STATE" in out and "_NET_WM_STATE_FULLSCREEN" not in out:
                cleared = True
                break
            time.sleep(0.4)
        check("x11 physical F11 again: fullscreen exited with the menu hidden", cleared)
        geometry_before = window_geometry(env)
        xtst_press(disp, "F12")
        state, matched = await_state(lambda: xprop_state(env), "_NET_WM_STATE_ABOVE")
        check("x11 physical F12: post-it entered through real key input", matched)
        decoration = frame_decoration(env)
        check("x11 physical F12: decoration positively removed",
              decoration == 0, f"motif decorations {decoration}")
        xtst_press(disp, "F12")
        time.sleep(3)
        state = xprop_state(env) or ""
        decoration_after = frame_decoration(env)
        geometry_after = window_geometry(env)
        pin_cleared = "_NET_WM_STATE_ABOVE" not in state
        frame_back = decoration_after is not None and decoration_after != 0
        geo_back = geometry_before is not None and geometry_before == geometry_after
        check("x11 physical F12 again: post-it left, pin cleared, frame and geometry restored",
              pin_cleared and frame_back and geo_back,
              f"state={state.strip()[:60]} decor={decoration_after} geo {geometry_before}->{geometry_after}")
        editor.terminate()
        try:
            editor.wait(4)
        except subprocess.TimeoutExpired:
            editor.kill()
            editor.wait()

        # --- regression: physical editing keys must survive the shortcut fix ---
        editor, elog = run_editor(env, "corekeys", root, probe)
        editors.append(editor)
        time.sleep(3)
        activate_editor(env, "vm-corekeys")
        for key in ("a", "b", "c"):
            xtst_press(disp, key)
        time.sleep(1.2)
        xtst_press(disp, "Control_L", "z")
        time.sleep(1.2)
        xtst_press(disp, "Control_L", "y")
        time.sleep(1.2)
        xtst_press(disp, "Control_L", "n")
        time.sleep(1.5)
        editor.terminate()
        try:
            editor.wait(4)
        except subprocess.TimeoutExpired:
            editor.kill()
            editor.wait()
        keylines = re.findall(r"STAGE corekeys LEN=(\d+) TABS=(\d+)",
                              open(elog.name, encoding="utf-8", errors="replace").read())
        lengths = [int(x[0]) for x in keylines]
        tabcounts = [int(x[1]) for x in keylines]
        # The document is born empty: typing grows it, Ctrl+Z shrinks it back,
        # Ctrl+Y grows it again — all through the physical shortcut path.
        grown = any(n >= 3 for n in lengths)
        shrunk = any(n == 0 for n in lengths[lengths.index(max(lengths)):]) if grown and max(lengths) >= 3 else False
        regrown = (0 in lengths and any(n >= 3 for n in lengths[lengths.index(0):])) if lengths else False
        newtab = max(tabcounts) >= 2 if tabcounts else False
        check("x11 physical corekeys: typing + Ctrl+Z + Ctrl+Y + Ctrl+N through real input",
              grown and shrunk and regrown and newtab, f"len {lengths[-8:]} tabs {tabcounts[-6:]}")

        # --- rapid same-command pair converges to the net direction ---
        editor, elog = run_editor(env, "pinpair", root, probe)
        editors.append(editor)
        time.sleep(4)   # the pair happens inside the probe at ~1s
        pair_state = xprop_state(env) or ""
        time.sleep(6)   # the third single click at +5s
        third_state = xprop_state(env) or ""
        editor.terminate()
        try:
            editor.wait(4)
        except subprocess.TimeoutExpired:
            editor.kill()
            editor.wait()
        check("x11 pinpair: rapid pair nets to original false, third single pins",
              "_NET_WM_STATE_ABOVE" not in pair_state and "_NET_WM_STATE_ABOVE" in third_state,
              f"pair={pair_state.strip()[:60]} third={third_state.strip()[:60]}")

        # --- external pin survives the post-it round trip ---
        editor, elog = run_editor(env, "pinmode", root, probe)
        editors.append(editor)
        time.sleep(1.0)
        # The window is identified by the editor PID, never by the focus-based
        # active window: re-created surfaces are found again, the measurement
        # always hits exactly the window under test.
        pre = inside = after = ""
        # The window id is re-looked-up inside the retry loop: at a fixed
        # moment after the process start the window may not be mapped yet,
        # and a one-shot empty lookup would silently skip the whole pin.
        pinscript = kwin_pin_script(root, "vm-pinmode")
        deadline = time.monotonic() + 10
        ack_path = root / f"ack-pinmode-x11"
        attempts = 0
        loaded = []
        pre = ""
        while time.monotonic() < deadline:
            attempts += 1
            name = "vmpinmode%d" % attempts
            kwin_pin_apply(env, pinscript, name)
            loaded.append(name)
            time.sleep(1.0)
            pre = xprop_state_pid(env, editor.pid, "vm-pinmode") or ""
            if "_NET_WM_STATE_ABOVE" in pre:
                break
        # The pinning helper is unloaded BEFORE the mode entry: otherwise its
        # windowAdded hook would itself re-pin the re-created surface and the
        # proof that the PRODUCT carries the pin through the mode is vacuous.
        kwin_unload(env, loaded)
        # READY/ACK: the probe holds its entry until the pin is confirmed —
        # the ack file is the single synchronization point, no fixed pauses.
        if "_NET_WM_STATE_ABOVE" in pre:
            ack_path.write_text("pinned")
        def wait_line(path, needle, timeout):
            deadline = time.monotonic() + timeout
            while time.monotonic() < deadline:
                try:
                    if needle in open(path, encoding="utf-8", errors="replace").read():
                        return True
                except OSError:
                    pass
                time.sleep(0.3)
            return False
        entered = wait_line(elog.name, "pinmode ENTERED", 12)
        time.sleep(2.0)  # mid-mode measurement point
        inside = xprop_state_pid(env, editor.pid, "vm-pinmode") or ""
        exited = wait_line(elog.name, "pinmode EXITED", 14)
        time.sleep(3.5)  # the restore convergence runs its course
        after = xprop_state_pid(env, editor.pid, "vm-pinmode") or ""
        editor.terminate()
        try:
            editor.wait(4)
        except subprocess.TimeoutExpired:
            editor.kill()
            editor.wait()
        after_none = after is None or after == ""
        try:
            winid_lines = [x for x in open(elog.name, encoding="utf-8", errors="replace").read().splitlines()
                           if "WINID" in x]
        except OSError:
            winid_lines = []
        check("x11 pinmode: external pin true before / inside / after post-it",
              entered and exited and "_NET_WM_STATE_ABOVE" in pre and "_NET_WM_STATE_ABOVE" in inside and "_NET_WM_STATE_ABOVE" in after,
              f"entered={entered} exited={exited} pre={'ABOVE' in pre} inside={'ABOVE' in inside} after={'ABOVE' in after} "
              f"afterread={'none' if after_none else 'ok'} winid={winid_lines} afterraw={(after or 'EMPTY')[:70]}")

        # --- pinrelease: externally UNPINNED before the post-it round trip ---
        # The user pinned the window from the editor, then removed the pin
        # through the window manager itself: the capture must honor the fresh
        # compositor false, never the stale wish. The pin helper is unloaded
        # before the entry so nothing re-pins the re-created surface secretly.
        editor, elog = run_editor(env, "pinrelease", root, probe)
        editors.append(editor)
        time.sleep(1.2)
        pinscript = kwin_pin_script(root, "vm-pinrelease")
        pin_deadline = time.monotonic() + 10
        loaded = []
        pinned = ""
        attempts = 0
        while time.monotonic() < pin_deadline:
            attempts += 1
            name = "vmpinrel%d" % attempts
            kwin_pin_apply(env, pinscript, name)
            loaded.append(name)
            time.sleep(1.0)
            state = xprop_state_pid(env, editor.pid, "vm-pinrelease") or ""
            if "_NET_WM_STATE_ABOVE" in state:
                pinned = state
                break
        kwin_unload(env, loaded)
        released = False
        if pinned:
            unpscript = kwin_unpin_script(root, "vm-pinrelease")
            kwin_pin_apply(env, unpscript, "vmunpinrel")
            unpin_deadline = time.monotonic() + 8
            while time.monotonic() < unpin_deadline:
                state = xprop_state_pid(env, editor.pid, "vm-pinrelease") or ""
                if "_NET_WM_STATE" in state and "_NET_WM_STATE_ABOVE" not in state:
                    released = True
                    break
                time.sleep(0.5)
        if released:
            (root / "ack-pinrelease-x11").write_text("unpinned")
        entered = wait_line(elog.name, "pinrelease ENTERED", 14)
        time.sleep(2.0)
        inside = xprop_state_pid(env, editor.pid, "vm-pinrelease") or ""
        exited = wait_line(elog.name, "pinrelease EXITED", 16)
        time.sleep(3.5)
        after = xprop_state_pid(env, editor.pid, "vm-pinrelease") or ""
        editor.terminate()
        try:
            editor.wait(4)
        except subprocess.TimeoutExpired:
            editor.kill()
            editor.wait()
        check("x11 pinrelease: external unpin before post-it keeps unpinned after exit",
              bool(pinned) and released and entered and exited
              and "_NET_WM_STATE_ABOVE" in inside and "_NET_WM_STATE" in after and "_NET_WM_STATE_ABOVE" not in after,
              f"pinned={'yes' if pinned else 'no'} released={released} entered={entered} exited={exited} "
              f"inside={'ABOVE' in inside} after_clear={'yes' if '_NET_WM_STATE_ABOVE' not in after else 'STILL-PINNED'}")

        # --- maxrestore: maximized by a physical titlebar double click, DF,
        # out through the REAL floating button, unmaximized physically ---
        editor, elog = run_editor(env, "maxrestore", root, probe)
        editors.append(editor)
        # The normal frame rect is the reference: measured once the window is
        # fully settled in its normal state, before anything happens.
        normal = None
        ref_deadline = time.monotonic() + 6
        while time.monotonic() < ref_deadline:
            rect = frame_rect_x11(env, editor.pid)
            state = xprop_state_pid(env, editor.pid) or ""
            if rect and "_NET_WM_STATE" in state and "MAXIMIZED" not in state:
                normal = rect
                break
            time.sleep(0.25)
        maximized = None
        if normal:
            fx, fy, fw, fh = normal["frame"]
            subprocess.run(["xdotool", "mousemove", str(int(fx + fw * 0.4)), str(fy + 12),
                            "click", "--repeat", "2", "--delay", "95", "1"],
                           env=env, capture_output=True, timeout=8)
            max_deadline = time.monotonic() + 6
            while time.monotonic() < max_deadline:
                state = xprop_state_pid(env, editor.pid) or ""
                if "_NET_WM_STATE_MAXIMIZED_VERT" in state and "_NET_WM_STATE_MAXIMIZED_HORZ" in state:
                    maximized = frame_rect_x11(env, editor.pid)
                    break
                time.sleep(0.3)
        if maximized:
            (root / "ack-maxrestore-x11").write_text("maximized")
        entered = wait_line(elog.name, "maxrestore ENTERED", 15)
        # The probe publishes the floating button position client-relative;
        # the click lands at the real screen position of that button.
        clicked = False
        point_deadline = time.monotonic() + 12
        while time.monotonic() < point_deadline and not clicked:
            point_file = root / "restore-point.json"
            rect = frame_rect_x11(env, editor.pid)
            if point_file.exists() and rect:
                try:
                    point = json.loads(point_file.read_text())
                    cx, cy = rect["client"][:2]
                    subprocess.run(["xdotool", "mousemove", str(int(cx + point["x"])), str(int(cy + point["y"])),
                                    "click", "1"], env=env, capture_output=True, timeout=8)
                    clicked = True
                except (ValueError, KeyError, OSError):
                    pass
            if not clicked:
                time.sleep(0.4)
        # Back to maximized: the mode exit must restore the maximized state,
        # and the frame rect must be the maximized one — not a client-shifted copy.
        back = None
        back_deadline = time.monotonic() + 10
        while time.monotonic() < back_deadline:
            state = xprop_state_pid(env, editor.pid) or ""
            if "_NET_WM_STATE_MAXIMIZED_VERT" in state and "_NET_WM_STATE_FULLSCREEN" not in state:
                back = frame_rect_x11(env, editor.pid)
                break
            time.sleep(0.4)
        # Unmaximize physically again: the compositor's own memory of the
        # normal rect must be intact — the original position AND size.
        unmax = None
        if back:
            fx, fy, fw, fh = back["frame"]
            time.sleep(0.6)
            subprocess.run(["xdotool", "mousemove", str(int(fx + fw * 0.4)), str(fy + 12),
                            "click", "--repeat", "2", "--delay", "95", "1"],
                           env=env, capture_output=True, timeout=8)
            unmax_deadline = time.monotonic() + 8
            while time.monotonic() < unmax_deadline:
                state = xprop_state_pid(env, editor.pid) or ""
                if "_NET_WM_STATE" in state and "MAXIMIZED" not in state:
                    rect = frame_rect_x11(env, editor.pid)
                    if rect:
                        unmax = rect
                        break
                time.sleep(0.4)
        editor.terminate()
        try:
            editor.wait(4)
        except subprocess.TimeoutExpired:
            editor.kill()
            editor.wait()
        def close_rect(a, b):
            return a and b and all(abs(x - y) <= 2 for x, y in zip(a["frame"], b["frame"]))
        check("x11 maxrestore: maximized DF cycle keeps maximized back, unmaximize returns the exact normal frame rect",
              bool(normal) and bool(maximized) and entered and clicked and bool(back) and bool(unmax)
              and close_rect(maximized, back) and close_rect(normal, unmax),
              f"normal={normal['frame'] if normal else None} max={'yes' if maximized else 'no'} entered={entered} "
              f"clicked={clicked} back={back['frame'] if back else None} unmax={unmax['frame'] if unmax else None}")

        # --- movedafter: a real titlebar drag right after the fullscreen exit
        # must survive — no deferred restoration pass may snap the window back.
        # The drag lands after the 1000ms pass and before the 1800ms one, the
        # exact window in which the regression pulled the window back at 2.1s.
        editor, elog = run_editor(env, "movedafter", root, probe)
        editors.append(editor)
        exited = wait_line(elog.name, "movedafter EXITED", 15)
        mv_normal = mv_dragged = mv_after = None
        if exited:
            settle_deadline = time.monotonic() + 3.5
            while time.monotonic() < settle_deadline:
                rect = frame_rect_x11(env, editor.pid)
                state = xprop_state_pid(env, editor.pid) or ""
                if rect and "_NET_WM_STATE_FULLSCREEN" not in state:
                    mv_normal = rect
                    break
                time.sleep(0.2)
        if mv_normal:
            time.sleep(1.0)  # past the 1000ms pass, inside the pre-1800ms window
            fx, fy, fw, fh = mv_normal["frame"]
            tx, ty = fx + 94, fy + 62
            # The drag is synthesized physical input: under heavy parallel
            # load individual motion events can be processed late or dropped,
            # so a drag that did not land is retried a bounded number of
            # times. The verification itself (the frame must reach the drop
            # point and stay there) is unchanged — the retry only makes the
            # stimulus reliable, never the assertion weaker.
            for _attempt in range(3):
                cur = frame_rect_x11(env, editor.pid)
                if cur:
                    fx, fy, fw, fh = cur["frame"]
                subprocess.run(["xdotool", "mousemove", str(int(fx + fw * 0.4)), str(fy + 12),
                                "mousedown", "1",
                                "mousemove", str(int(fx + fw * 0.4 + 30)), str(fy + 12 + 20),
                                "mousemove", str(int(tx + fw * 0.4)), str(ty + 12),
                                "mouseup", "1"],
                               env=env, capture_output=True, timeout=8)
                drag_deadline = time.monotonic() + 5
                while time.monotonic() < drag_deadline:
                    rect = frame_rect_x11(env, editor.pid)
                    if rect and abs(rect["frame"][0] - tx) <= 4 and abs(rect["frame"][1] - ty) <= 4:
                        mv_dragged = rect
                        break
                    time.sleep(0.25)
                if mv_dragged:
                    break
        if mv_dragged:
            # Past every deferred pass of the original series (1800ms after
            # the restore) plus margin: nothing may move the window any more.
            time.sleep(2.2)
            mv_after = frame_rect_x11(env, editor.pid)
        editor.terminate()
        try:
            editor.wait(4)
        except subprocess.TimeoutExpired:
            editor.kill()
            editor.wait()
        kept = (mv_dragged and mv_after
                and all(abs(x - y) <= 4 for x, y in zip(mv_dragged["frame"], mv_after["frame"])))
        check("x11 movedafter: user drag right after the fullscreen exit is never snapped back",
              bool(mv_normal) and bool(mv_dragged) and bool(kept),
              f"normal={mv_normal['frame'] if mv_normal else None} dragged={mv_dragged['frame'] if mv_dragged else None} "
              f"after={mv_after['frame'] if mv_after else None}")

        # --- distraction-free margins measured at the real Scintilla ---
        editor, elog = run_editor(env, "margins", root, probe)
        editors.append(editor)
        time.sleep(12)
        editor.terminate()
        try:
            editor.wait(4)
        except subprocess.TimeoutExpired:
            editor.kill()
            editor.wait()
        marks = {}
        for hit in re.findall(r"STAGE margins (\w+) L=(\d+) R=(\d+) W=(\d+)",
                              open(elog.name, encoding="utf-8", errors="replace").read()):
            marks[hit[0]] = hit[1:]
        def margin(mark):
            v = marks.get(mark)
            return (int(v[0]), int(v[1]), int(v[2])) if v else None
        base_m, in_m, rest_m = margin("baseline"), margin("inside"), margin("restored")
        wide = in_m and in_m[0] > 100 and in_m[1] > 100 and abs(in_m[0] - in_m[1]) < max(1, in_m[2]) // 8
        exact = base_m and rest_m and base_m[0] == rest_m[0] and base_m[1] == rest_m[1]
        check("x11 margins: distraction padding near width/4 both sides, restored exactly",
              bool(wide) and bool(exact), f"baseline={base_m} inside={in_m} restored={rest_m}")

        # --- settled and rapid mode round trips on the real compositor ---
        # settle: fully settled F11/F12/distraction-free round trip, every step
        # >=1.8s like the external acceptance; rapid: distraction-free entered
        # immediately after the post-it exit. The compositor state and the real
        # window geometry decide, never the probe's own belief.
        editor, elog = run_editor(env, "settle", root, probe)
        editors.append(editor)
        # The reference geometry is the FIRST successful reading, taken before
        # the probe's own clock fires the first mode command — a fixed sleep
        # would race the exposure of the window and could freeze the already
        # fullscreen size as the false reference.
        geo_initial = None
        ref_deadline = time.monotonic() + 3
        while time.monotonic() < ref_deadline:
            out = xprop_state_pid(env, editor.pid) or ""
            geo = geometry_pid(env, editor.pid)
            if geo and "_NET_WM_STATE_FULLSCREEN" not in out:
                geo_initial = geo
                break
            time.sleep(0.15)
        st, s_full = await_state(lambda: xprop_state_pid(env, editor.pid), "_NET_WM_STATE_FULLSCREEN")
        st, s_norm = await_state(lambda: xprop_state_pid(env, editor.pid), None, timeout=10)
        # wait until fullscreen cleared again
        deadline = time.monotonic() + 12
        cleared = False
        while time.monotonic() < deadline:
            out = xprop_state_pid(env, editor.pid) or ""
            if "_NET_WM_STATE" in out and "_NET_WM_STATE_FULLSCREEN" not in out:
                cleared = True
                break
            time.sleep(0.4)
        st, s_pin = await_state(lambda: xprop_state_pid(env, editor.pid), "_NET_WM_STATE_ABOVE", timeout=12)
        time.sleep(9.0)  # remainder of the post-it exit and the DF round trip
        deadline = time.monotonic() + 16
        final_state = ""
        while time.monotonic() < deadline:
            probe_done = False
            try:
                probe_done = "settle DONE" in open(elog.name, encoding="utf-8", errors="replace").read()
            except OSError:
                pass
            out = xprop_state_pid(env, editor.pid) or ""
            if probe_done and "_NET_WM_STATE" in out and "_NET_WM_STATE_FULLSCREEN" not in out \
                    and "_NET_WM_STATE_ABOVE" not in out:
                final_state = out
                break
            time.sleep(0.5)
        geo_final = geometry_pid(env, editor.pid)
        editor.terminate()
        try:
            editor.wait(4)
        except subprocess.TimeoutExpired:
            editor.kill()
            editor.wait()
        geo_same = geo_initial is not None and geo_final is not None and \
            abs(geo_initial[0] - geo_final[0]) <= 4 and abs(geo_initial[1] - geo_final[1]) <= 4
        check("x11 settle: fullscreen/post-it/DF round trip ends windowed, unpinned, geometry restored",
              s_full and cleared and s_pin and bool(final_state) and geo_same,
              f"full={s_full} cleared={cleared} pin={s_pin} final={'yes' if final_state else 'no'} geo {geo_initial}->{geo_final}")

        editor, elog = run_editor(env, "rapid", root, probe)
        editors.append(editor)
        # inside the rapidly entered distraction-free BOTH flags must hold even
        # though the post-it exit landed a blink earlier
        deadline = time.monotonic() + 9
        both = False
        while time.monotonic() < deadline:
            out = xprop_state_pid(env, editor.pid) or ""
            if "_NET_WM_STATE_FULLSCREEN" in out and "_NET_WM_STATE_ABOVE" in out:
                both = True
                break
            time.sleep(0.4)
        deadline = time.monotonic() + 14
        clean = ""
        while time.monotonic() < deadline:
            probe_done = False
            try:
                probe_done = "rapid DONE" in open(elog.name, encoding="utf-8", errors="replace").read()
            except OSError:
                pass
            out = xprop_state_pid(env, editor.pid) or ""
            if probe_done and "_NET_WM_STATE" in out and "_NET_WM_STATE_FULLSCREEN" not in out \
                    and "_NET_WM_STATE_ABOVE" not in out:
                clean = out
                break
            time.sleep(0.5)
        editor.terminate()
        try:
            editor.wait(4)
        except subprocess.TimeoutExpired:
            editor.kill()
            editor.wait()
        check("x11 rapid: distraction-free right after post-it keeps both flags inside, clean windowed exit",
              both and bool(clean), f"both={both} clean={'yes' if clean else 'no'}")
    finally:
        # X11 reflection runs while the compositor is still alive: pinned
        # externally through the EWMH client message — exactly what the window
        # manager's own menu does — the View menu must then show the command
        # checked and the first click must unpin, all measured through the real
        # atoms of the window, no re-creation. Teardown follows after it.
        editor, elog = run_editor(env, "reflect", root, probe)
        editors.append(editor)
        # The probe opens the menu on its own in-editor clock, so the external
        # pin must land well before that: start early and keep retrying.
        time.sleep(1.2)
        pinned = ""
        # The compositor pins the window itself through its stock scripting —
        # the same backend as the window manager's own menu, immune to the
        # activation lottery of foreign EWMH client messages.
        pinscript = kwin_pin_script(root, "vm-reflect")
        pin_deadline = time.monotonic() + 10
        attempts = 0
        while time.monotonic() < pin_deadline:
            attempts += 1
            kwin_pin_apply(env, pinscript, "vmpinreflect%d" % attempts)
            time.sleep(1.0)
            state = xprop_state_pid(env, editor.pid, "vm-reflect") or ""
            if "_NET_WM_STATE_ABOVE" in state:
                pinned = state
                break
        # the probe then opens the menu, reads CHECKED and clicks once — the
        # unpin is measured on the pid-bound window, never before the probe's
        # own CHECKED ack line exists in its log
        deadline = time.monotonic() + 18
        unpinned = ""
        while time.monotonic() < deadline:
            try:
                acked = "CHECKED=1" in open(elog.name, encoding="utf-8", errors="replace").read()
            except OSError:
                acked = False
            state = xprop_state_pid(env, editor.pid, "vm-reflect") or ""
            if pinned and acked and "_NET_WM_STATE_ABOVE" not in state:
                unpinned = state
                break
            time.sleep(0.6)
        editor.terminate()
        try:
            editor.wait(4)
        except subprocess.TimeoutExpired:
            editor.kill()
            editor.wait()
        reflected = False
        try:
            reflected = "CHECKED=1" in open(elog.name, encoding="utf-8", errors="replace").read()
        except OSError:
            pass
        check("x11 reflect: externally pinned window shows checked menu, first click unpins",
              "_NET_WM_STATE_ABOVE" in pinned and reflected and bool(unpinned),
              f"extpinned={'_NET_WM_STATE_ABOVE' in pinned} menuReflect={reflected} unpinned={bool(unpinned)}")
        # Reverse startup order, every cleanup path included: editors first,
        # then compositor, private dbus and finally the Xvfb server itself.
        # The teardown is verified — a reaped child is part of the contract.
        reaped = [stop(editor) for editor in editors]
        reaped.append(stop(kwin))
        reaped.append(stop(dbus))
        reaped.append(stop(display))
        log.close()
        private_desktop.release(dbus_sockdir)
        check("x11 teardown: own editors/kwin/private dbus/Xvfb all reaped",
              bool(reaped) and all(reaped),
              f"{sum(reaped)}/{len(reaped)} reaped")


def scenario_wayland(root, env, probe):
    print("== Wayland: private kwin_wayland --virtual + scripting observer ==", flush=True)
    wl = dict(env)
    for n in ("DISPLAY", "XAUTHORITY", "QT_QPA_PLATFORM", "WAYLAND_DISPLAY", "XDG_SESSION_ID", "XDG_SEAT", "SESSION_MANAGER",
              "DBUS_SESSION_BUS_ADDRESS", "DBUS_STARTER_ADDRESS", "DBUS_STARTER_BUS_TYPE"):
        wl.pop(n, None)
    # Ownership closes from the very first acquired resource: every handle
    # starts empty and the finally below releases exactly what was created —
    # a compositor binary that cannot even exec must not strand the already
    # running private bus or the two directories.
    editors = []
    observer_output = []
    runtime = None
    dbus = None
    dbus_sockdir = None
    wm = None
    kwin_log = None
    reader_thread = None
    try:
        runtime = Path(tempfile.mkdtemp(prefix="nppvm-wl-", dir="/tmp"))
        runtime.chmod(0o700)
        dbus, address, dbus_pid, dbus_sockdir = start_dbus(wl, root)
        # KWin suppresses script print() output by default; the observer needs it.
        wl.update(XDG_SESSION_TYPE="wayland", LIBGL_ALWAYS_SOFTWARE="1", QT_QUICK_BACKEND="software",
                  KWIN_COMPOSE="Q", GALLIUM_DRIVER="llvmpipe", NO_AT_BRIDGE="1",
                  QT_LOGGING_RULES="*.debug=true",
                  XDG_RUNTIME_DIR=str(runtime), DBUS_SESSION_BUS_ADDRESS=address)
        wl.pop("LD_PRELOAD", None)
        wl.pop("LD_LIBRARY_PATH", None)
        socket = private_desktop.unique_socket_name("npp-vm-wl")
        script = root / "vmobs.js"
        script.write_text(SCRIPT)
        kwin_log = (root / "kwin-wl.log").open("wb")
        wm = private_desktop.spawn(["kwin_wayland", "--virtual", "--width", "1280", "--height", "800",
                               "--no-lockscreen", "--no-global-shortcuts", "--no-kactivities",
                               "--socket", socket], env=wl, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)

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

        def poll(stage=None, pid=None):
            kwin_observe(wl, script, str(time.monotonic_ns() % 100000))
            time.sleep(0.6)
            drain()
            # Windows are told apart by the PID of the editor process — immune to
            # surface re-creation, byte-identical captions of twin stages and any
            # title rewriting; a caption tag would prove the wrong window.
            needle = "pid=%d " % pid if pid else None
            for line in reversed(observer_output):
                # KWin script print() arrives prefixed (qml/js debug category).
                marker = line.find("VMOBS ")
                if marker < 0:
                    continue
                if needle is not None and needle not in line:
                    continue  # a different editor of this same private session
                return line[marker:]
            return None

        deadline = time.monotonic() + 10
        while not (runtime / socket).is_socket():
            if time.monotonic() > deadline or wm.poll() is not None:
                kwin_log.close()
                raise RuntimeError("private KWin Wayland compositor startup failed")
            time.sleep(.05)
        wle = dict(wl, WAYLAND_DISPLAY=socket, QT_QPA_PLATFORM="wayland")
        # KWin scripting needs a moment before print() output of freshly loaded
        # scripts reaches the log — without a warm-up the first stage measured
        # silence even though everything worked. Spin the observer until the
        # first real answer arrives.
        warm_deadline = time.monotonic() + 12
        while time.monotonic() < warm_deadline:
            kwin_observe(wl, script, "warm" + str(time.monotonic_ns() % 100000))
            time.sleep(0.7)
            drain()
            if any("VMOBS-END" in line for line in observer_output):
                break
        # xdg-shell has no always-on-top state a client could request, so the
        # product performs the toggle through the stock KRunner backend that
        # KWin itself ships — verified here end-to-end: the compositor must
        # report keepAbove=true after the menu command, never a script install
        # or a settings write. X11 keeps the native _NET_WM_STATE_ABOVE path.
        editor, elog = run_editor(wle, "baseline", root, probe)
        editors.append(editor)
        state, matched = await_state(lambda: poll("baseline", editor.pid), "VMOBS")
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
                              ("alwaysontop", "keepAbove=true"),
                              ("postit", "keepAbove=true"),
                              ("distractionfree", "fullScreen=true")):
            editor, elog = run_editor(wle, stage, root, probe)
            editors.append(editor)
            state, matched = await_state(lambda: poll(stage, editor.pid), needle)
            pin_inside = False
            if stage == "distractionfree":
                # Fullscreen matches first — the pin arrives on the compositor
                # a moment later through the serialized driver, so it needs
                # its own wait instead of reusing the fullscreen-matched line.
                _st2, pin_inside = await_state(lambda: poll(stage, editor.pid), "keepAbove=true", timeout=10)
            editor.terminate()
            try:
                editor.wait(4)
            except subprocess.TimeoutExpired:
                editor.kill()
                editor.wait()
            ok = matched
            label = f"wayland {stage}: {needle} via KWin scripting"
            check(label, ok, (state or "no VMOBS line").strip()[:130])
            if not ok:
                qprobe = subprocess.run(["qdbus", "org.kde.KWin", "/Scripting"], env=wl,
                                        capture_output=True, text=True, timeout=5)
                print("  scripting iface:", qprobe.stdout[:150].replace("\n", " | "), qprobe.stderr[:100], flush=True)
                drain()
                tail = "".join(observer_output[-8:])[:400]
                print("  compositor output tail:", tail, flush=True)
            if stage == "distractionfree":
                check("wayland distractionfree: keep-above through the KWin runner integration",
                      pin_inside)

        # One user click pins, the repeated click removes the pin again.
        editor, elog = run_editor(wle, "alwaystoggle", root, probe)
        editors.append(editor)
        state, matched = await_state(lambda: poll("alwaystoggle", editor.pid), "keepAbove=true")
        mid = matched
        state2, matched2 = await_state(lambda: poll("alwaystoggle", editor.pid), "keepAbove=false", timeout=18)
        editor.terminate()
        try:
            editor.wait(4)
        except subprocess.TimeoutExpired:
            editor.kill()
            editor.wait()
        check("wayland alwaystoggle: keepAbove false→true by first click, back to false by second",
              mid and matched2, f"pinned={mid} unpinned={matched2}")

        # Externally pinned window (the compositor itself pins it, like the
        # user through the KWin system menu): opening the View menu must show
        # the command checked, and the first click then unpins.
        editor, elog = run_editor(wle, "reflect", root, probe)
        editors.append(editor)
        time.sleep(1.5)
        pin = subprocess.run(
            ["qdbus", "org.kde.KWin", "/Scripting", "org.kde.kwin.Scripting.loadScript",
             os.path.join(os.path.dirname(os.path.abspath(__file__)), "vm-pin.js"), "vmpin"],
            env=wl, capture_output=True, text=True, timeout=8)
        subprocess.run(["qdbus", "org.kde.KWin", "/Scripting", "org.kde.kwin.Scripting.start"],
                       env=wl, capture_output=True, text=True, timeout=8)
        state, matched = await_state(lambda: poll("reflect", editor.pid), "keepAbove=true")
        state2, matched2 = await_state(lambda: poll("reflect", editor.pid), "keepAbove=false", timeout=20)
        editor.terminate()
        try:
            editor.wait(4)
        except subprocess.TimeoutExpired:
            editor.kill()
            editor.wait()
        reflected = False
        try:
            reflected = "CHECKED=1" in open(elog.name, encoding="utf-8", errors="replace").read()
        except OSError:
            pass
        check("wayland reflect: externally pinned window shows checked menu, first click unpins",
              matched and reflected and matched2,
              f"extpinned={matched} menuReflect={reflected} unpinned={matched2}")

        # Rapid same-command pair must converge to the net direction — the
        # serialized driver queries fresh state and toggles only when needed.
        editor, elog = run_editor(wle, "pinpair", root, probe)
        editors.append(editor)
        time.sleep(4)   # the pair fires inside the probe at ~1s of its clock
        state, pair_off = await_state(lambda: poll("pinpair", editor.pid), "keepAbove=false")
        time.sleep(5.5) # the third single click at +5s
        state, third_on = await_state(lambda: poll("pinpair", editor.pid), "keepAbove=true", timeout=16)
        editor.terminate()
        try:
            editor.wait(4)
        except subprocess.TimeoutExpired:
            editor.kill()
            editor.wait()
        check("wayland pinpair: rapid pair nets to original false, third single pins",
              pair_off and third_on, f"pair_off={pair_off} third_on={third_on}")

        # External pin survives the whole post-it round trip on Wayland too:
        # pinned by the compositor itself before the mode, still pinned inside
        # and after leaving — the restoration is an absolute target, never a
        # blind toggle and never the Qt flag.
        pinscript = kwin_pin_script(root, "vm-pinmode")
        editor, elog = run_editor(wle, "pinmode", root, probe)
        editors.append(editor)
        time.sleep(1.2)
        # The one-shot pin script is re-armed until the compositor truth shows
        # the pin: fired before the window exists it would pin nothing at all.
        pre = False
        pin_deadline = time.monotonic() + 10
        loaded = []
        while time.monotonic() < pin_deadline:
            name = "vmpinmode%d" % int(time.monotonic() * 1000)
            subprocess.run(["qdbus", "org.kde.KWin", "/Scripting", "org.kde.kwin.Scripting.loadScript",
                            str(pinscript), name], env=wl, capture_output=True, timeout=8)
            subprocess.run(["qdbus", "org.kde.KWin", "/Scripting", "org.kde.kwin.Scripting.start"],
                           env=wl, capture_output=True, timeout=8)
            loaded.append(name)
            state, pre = await_state(lambda: poll("pinmode", editor.pid), "keepAbove=true", timeout=3)
            if pre:
                break
            time.sleep(0.8)
        # Unloaded before the entry — the hook must not re-pin the re-created
        # surface itself, the proof belongs to the product alone.
        kwin_unload(env, loaded)
        # READY/ACK: the probe holds its entry until the confirmed pin.
        if pre:
            (root / "ack-pinmode-wl").write_text("pinned")
        def wait_line(path, needle, timeout):
            deadline = time.monotonic() + timeout
            while time.monotonic() < deadline:
                try:
                    if needle in open(path, encoding="utf-8", errors="replace").read():
                        return True
                except OSError:
                    pass
                time.sleep(0.3)
            return False
        entered = wait_line(elog.name, "pinmode ENTERED", 14)
        time.sleep(2.0)
        state, inside = await_state(lambda: poll("pinmode", editor.pid), "keepAbove=true", timeout=6)
        exited = wait_line(elog.name, "pinmode EXITED", 16)
        time.sleep(3.5)  # the restore convergence runs its course
        state, after = await_state(lambda: poll("pinmode", editor.pid), "keepAbove=true", timeout=6)
        editor.terminate()
        try:
            editor.wait(4)
        except subprocess.TimeoutExpired:
            editor.kill()
            editor.wait()
        check("wayland pinmode: external pin true before / inside / after post-it",
              entered and exited and pre and inside and after,
              f"entered={entered} exited={exited} pre={pre} inside={inside} after={after}")

        # --- pinrelease: external unpin honored before the post-it round trip ---
        editor, elog = run_editor(wle, "pinrelease", root, probe)
        editors.append(editor)
        time.sleep(1.2)
        pinscript = kwin_pin_script(root, "vm-pinrelease")
        loaded = []
        pinned = False
        pin_deadline = time.monotonic() + 10
        while time.monotonic() < pin_deadline:
            name = "vmpinrel%d" % int(time.monotonic() * 1000)
            kwin_pin_apply(wl, pinscript, name)
            loaded.append(name)
            state, pinned = await_state(lambda: poll("pinrelease", editor.pid), "keepAbove=true", timeout=3)
            if pinned:
                break
        kwin_unload(wl, loaded)
        released = False
        if pinned:
            unpscript = kwin_unpin_script(root, "vm-pinrelease")
            kwin_pin_apply(wl, unpscript, "vmunpinrel")
            state, released = await_state(lambda: poll("pinrelease", editor.pid), "keepAbove=false", timeout=8)
        if released:
            (root / "ack-pinrelease-wl").write_text("unpinned")
        entered = wait_line(elog.name, "pinrelease ENTERED", 14)
        time.sleep(2.0)
        state, inside = await_state(lambda: poll("pinrelease", editor.pid), "keepAbove=true", timeout=6)
        exited = wait_line(elog.name, "pinrelease EXITED", 16)
        time.sleep(3.5)
        deadline = time.monotonic() + 8
        after_clear = False
        last_line = ""
        while time.monotonic() < deadline:
            line = poll("pinrelease", editor.pid) or ""
            if line:
                last_line = line
                if "keepAbove=false" in line:
                    after_clear = True
                    break
            time.sleep(0.5)
        editor.terminate()
        try:
            editor.wait(4)
        except subprocess.TimeoutExpired:
            editor.kill()
            editor.wait()
        check("wayland pinrelease: external unpin before post-it keeps unpinned after exit",
              pinned and released and entered and exited and inside and after_clear,
              f"pinned={pinned} released={released} entered={entered} exited={exited} inside={inside} after_clear={after_clear}")

        # --- maxrestore on Wayland: maximized DF cycle keeps the normal rect ---
        # The compositor itself maximizes/unmaximizes through its scripting —
        # headless KWin has no physical pointer; the geometry contract under
        # test (normal rect surviving the mode) is input-independent. The mode
        # exit still goes through the REAL floating button, pressed by the probe.
        editor, elog = run_editor(wle, "maxrestore", root, probe)
        editors.append(editor)
        normal = None
        ref_deadline = time.monotonic() + 6
        while time.monotonic() < ref_deadline:
            line = poll("maxrestore", editor.pid) or ""
            m = re.search(r"x=(-?[\d.]+) y=(-?[\d.]+) w=([\d.]+) h=([\d.]+)", line)
            if m and "fullScreen=false" in line:
                normal = tuple(float(m.group(i)) for i in (1, 2, 3, 4))
                break
            time.sleep(0.3)
        # The probe itself maximizes the window by the client request before
        # the entry — the harness only confirms the real compositor state.
        maximized = False
        if normal:
            # Release the probe's own client-side maximization only now that
            # the normal rect is measured — the ordering race otherwise lets
            # the first observation already be the maximized frame.
            (root / "ack-normal-maxrestore").write_text("measured")
            max_deadline = time.monotonic() + 8
            while time.monotonic() < max_deadline:
                line = poll("maxrestore", editor.pid) or ""
                mm = re.search(r"w=([\d.]+) h=([\d.]+)", line)
                if mm and normal and float(mm.group(1)) > normal[2] + 40:
                    maximized = True
                    break
                time.sleep(0.4)
        if maximized:
            (root / "ack-maxrestore-wl").write_text("maximized")
        entered = wait_line(elog.name, "maxrestore ENTERED", 15)
        # The probe presses the real floating button itself (headless: no
        # pointer); wait for the return to the maximized windowed state.
        back = None
        back_deadline = time.monotonic() + 16
        while time.monotonic() < back_deadline:
            line = poll("maxrestore", editor.pid) or ""
            if "fullScreen=false" in line:
                m = re.search(r"x=(-?[\d.]+) y=(-?[\d.]+) w=([\d.]+) h=([\d.]+)", line)
                if m:
                    wv, hv = float(m.group(3)), float(m.group(4))
                    if normal and wv > normal[2] + 40:
                        back = (float(m.group(1)), float(m.group(2)), wv, hv)
                        break
            time.sleep(0.5)
        # Unmaximize through the compositor: the normal rect must come back —
        # the memory belongs to KWin, the product just must not overwrite it.
        unmax = None
        if back:
            unmaxjs = root / "vm-unmaximize.js"
            unmaxjs.write_text(
                "(function(){var cs=workspace.clientList?workspace.clientList():workspace.windowList();"
                "for(var i=0;i<cs.length;i++){var c=cs[i];"
                "if(c.caption.indexOf('[vm-maxrestore]')>=0){"
                "c.setMaximize(false,false);print('VMUNMAX '+c.caption);}}})();\n")
            kwin_pin_apply(wl, unmaxjs, "vmunmax")
            un_deadline = time.monotonic() + 10
            while time.monotonic() < un_deadline:
                line = poll("maxrestore", editor.pid) or ""
                m = re.search(r"x=(-?[\d.]+) y=(-?[\d.]+) w=([\d.]+) h=([\d.]+)", line)
                if m and "fullScreen=false" in line:
                    wv = float(m.group(3))
                    if normal and abs(wv - normal[2]) < 40:
                        unmax = (float(m.group(1)), float(m.group(2)), wv, float(m.group(4)))
                        break
                time.sleep(0.5)
        editor.terminate()
        try:
            editor.wait(4)
        except subprocess.TimeoutExpired:
            editor.kill()
            editor.wait()
        def close4(a, b, tol=8.0):
            return a and b and all(abs(x - y) <= tol for x, y in zip(a, b))
        tail_lines = []
        for line in observer_output:
            marker = line.find("VMOBS ")
            if marker >= 0 and ("pid=%d " % editor.pid) in line:
                tail_lines.append(line[marker:].strip()[:120])
        check("wayland maxrestore: maximized DF cycle keeps maximized back, unmaximize returns the normal rect",
              bool(normal) and maximized and entered and bool(back) and bool(unmax)
              and close4(normal, unmax),
              f"normal={normal} max={maximized} entered={entered} back={back} unmax={unmax} tail={tail_lines[-6:]}")

        # --- movedafter on Wayland: an external re-placement right after the
        # fullscreen exit must survive. Headless KWin has no pointer to drag,
        # so the compositor itself re-places the window through scripting —
        # for the client that is the same foreign geometry change a user drag
        # produces, and no deferred restoration pass may snap it back.
        editor, elog = run_editor(wle, "movedafter", root, probe)
        editors.append(editor)
        exited = wait_line(elog.name, "movedafter EXITED", 15)
        wmv_normal = wmv_dragged = wmv_after = None

        def wmv_poll():
            line = poll("movedafter", editor.pid) or ""
            m = re.search(r"x=([\d.-]+) y=([\d.-]+) w=([\d.]+) h=([\d.]+)", line)
            return (float(m.group(1)), float(m.group(2)), float(m.group(3)), float(m.group(4))) if m else None

        if exited:
            settle_deadline = time.monotonic() + 3.5
            while time.monotonic() < settle_deadline:
                line = poll("movedafter", editor.pid) or ""
                rect = wmv_poll()
                if rect and "fullScreen=false" in line:
                    wmv_normal = rect
                    break
                time.sleep(0.2)
        if wmv_normal:
            time.sleep(1.0)
            tx, ty = wmv_normal[0] + 94, wmv_normal[1] + 62
            mvjs = root / "vm-move.js"
            mvjs.write_text(
                "(function(){var cs=workspace.windowList();print('VMMOVE-DIAG wins='+cs.length);"
                "for(var i=0;i<cs.length;i++){var c=cs[i];"
                "print('VMMOVE-DIAG caption='+c.caption);"
                "if(c.caption.indexOf('[vm-movedafter]')>=0){"
                "try{c.frameGeometry={x:%d,y:%d,width:c.frameGeometry.width,height:c.frameGeometry.height};"
                "print('VMMOVE ok x='+c.frameGeometry.x+' y='+c.frameGeometry.y);}catch(e){print('VMMOVE err '+e);}"
                "}}})();\n" % (int(tx), int(ty)))
            kwin_pin_apply(wl, mvjs, "vmmove")
            drag_deadline = time.monotonic() + 5
            while time.monotonic() < drag_deadline:
                rect = wmv_poll()
                if rect and abs(rect[0] - tx) <= 4 and abs(rect[1] - ty) <= 4:
                    wmv_dragged = rect
                    break
                time.sleep(0.25)
        if wmv_dragged:
            time.sleep(2.2)
            wmv_after = wmv_poll()
        editor.terminate()
        try:
            editor.wait(4)
        except subprocess.TimeoutExpired:
            editor.kill()
            editor.wait()
        def wclose(a, b):
            return a and b and all(abs(x - y) <= 4 for x, y in zip(a, b))
        mvdiag = [ln[ln.find("VMMOVE"):].strip()[:100] for ln in observer_output if "VMMOVE" in ln][-6:]
        check("wayland movedafter: external re-placement right after the fullscreen exit is never snapped back",
              bool(wmv_normal) and bool(wmv_dragged) and wclose(wmv_dragged, wmv_after),
              f"normal={wmv_normal} dragged={wmv_dragged} after={wmv_after} diag={mvdiag}")

        # Distraction-free margins at the real Scintilla of the active view.
        editor, elog = run_editor(wle, "margins", root, probe)
        editors.append(editor)
        time.sleep(12)
        editor.terminate()
        try:
            editor.wait(4)
        except subprocess.TimeoutExpired:
            editor.kill()
            editor.wait()
        marks = {}
        for hit in re.findall(r"STAGE margins (\w+) L=(\d+) R=(\d+) W=(\d+)",
                              open(elog.name, encoding="utf-8", errors="replace").read()):
            marks[hit[0]] = hit[1:]
        def wmargin(mark):
            v = marks.get(mark)
            return (int(v[0]), int(v[1]), int(v[2])) if v else None
        base_m, in_m, rest_m = wmargin("baseline"), wmargin("inside"), wmargin("restored")
        wide = in_m and in_m[0] > 100 and in_m[1] > 100 and abs(in_m[0] - in_m[1]) < max(1, in_m[2]) // 8
        exact = base_m and rest_m and base_m[0] == rest_m[0] and base_m[1] == rest_m[1]
        check("wayland margins: distraction padding near width/4 both sides, restored exactly",
              bool(wide) and bool(exact), f"baseline={base_m} inside={in_m} restored={rest_m}")

        # --- settled and rapid round trips, measured in the compositor truth ---
        editor, elog = run_editor(wle, "settle", root, probe)
        editors.append(editor)
        geo_initial = None
        ref_deadline = time.monotonic() + 3
        while time.monotonic() < ref_deadline:
            line = poll("settle", editor.pid) or ""
            m_geo = re.search(r"w=(\d+) h=(\d+)", line)
            if m_geo and "fullScreen=false" in line:
                geo_initial = (int(m_geo.group(1)), int(m_geo.group(2)))
                break
            time.sleep(0.3)
        st, s_full = await_state(lambda: poll("settle", editor.pid), "fullScreen=true", timeout=14)
        st, s_norm = await_state(lambda: poll("settle", editor.pid), "fullScreen=false", timeout=14)
        st, s_pin = await_state(lambda: poll("settle", editor.pid), "keepAbove=true", timeout=14)
        deadline = time.monotonic() + 22
        final_line = ""
        while time.monotonic() < deadline:
            probe_done = False
            try:
                probe_done = "settle DONE" in open(elog.name, encoding="utf-8", errors="replace").read()
            except OSError:
                pass
            line = poll("settle", editor.pid) or ""
            if probe_done and "fullScreen=false" in line and "keepAbove=false" in line:
                final_line = line
                break
            time.sleep(0.5)
        geo_final = None
        m_geo = re.search(r"w=(\d+) h=(\d+)", final_line)
        if m_geo:
            geo_final = (int(m_geo.group(1)), int(m_geo.group(2)))
        editor.terminate()
        try:
            editor.wait(4)
        except subprocess.TimeoutExpired:
            editor.kill()
            editor.wait()
        geo_same = geo_initial is not None and geo_final is not None and \
            abs(geo_initial[0] - geo_final[0]) <= 4 and abs(geo_initial[1] - geo_final[1]) <= 4
        check("wayland settle: fullscreen/post-it/DF round trip ends windowed, unpinned, geometry restored",
              s_full and s_norm and s_pin and bool(final_line) and geo_same,
              f"full={s_full} norm={s_norm} pin={s_pin} final={'yes' if final_line else 'no'} geo {geo_initial}->{geo_final}")

        editor, elog = run_editor(wle, "rapid", root, probe)
        editors.append(editor)
        deadline = time.monotonic() + 10
        both = False
        while time.monotonic() < deadline:
            line = poll("rapid", editor.pid) or ""
            if "fullScreen=true" in line and "keepAbove=true" in line:
                both = True
                break
            time.sleep(0.4)
        deadline = time.monotonic() + 16
        clean = ""
        while time.monotonic() < deadline:
            probe_done = False
            try:
                probe_done = "rapid DONE" in open(elog.name, encoding="utf-8", errors="replace").read()
            except OSError:
                pass
            line = poll("rapid", editor.pid) or ""
            if probe_done and "fullScreen=false" in line and "keepAbove=false" in line:
                clean = line
                break
            time.sleep(0.5)
        editor.terminate()
        try:
            editor.wait(4)
        except subprocess.TimeoutExpired:
            editor.kill()
            editor.wait()
        check("wayland rapid: distraction-free right after post-it keeps both flags inside, clean windowed exit",
              both and bool(clean), f"both={both} clean={'yes' if clean else 'no'}")

        # No session bus at all: the click must not leave a misleading checked
        # menu item — without the backend nothing can be pinned and the visual
        # state has to stay honest.
        absent_env = dict(wle, DBUS_SESSION_BUS_ADDRESS="unix:path=/nonexistent-npp-pin")
        editor, elog = run_editor(absent_env, "absent", root, probe)
        editors.append(editor)
        time.sleep(8)
        editor.terminate()
        try:
            editor.wait(4)
        except subprocess.TimeoutExpired:
            editor.kill()
            editor.wait()
        absent_state = ""
        try:
            absent_state = open(elog.name, encoding="utf-8", errors="replace").read()
        except OSError:
            pass
        check("wayland absent: unreachable backend never leaves a misleading checked menu",
              "CLICKED" in absent_state and "CHECKED=0" in absent_state,
              absent_state.strip().replace("\n", " | ")[-110:])
    finally:
        # Partial-startup safe: only the resources that were actually
        # acquired are stopped/removed, the original exception is preserved.
        reaped = [stop(editor) for editor in editors]
        if wm is not None:
            reaped.append(stop(wm))
        if dbus is not None:
            reaped.append(stop(dbus))
        if reader_thread is not None:
            # The journal reader must finish once the compositor is gone: the
            # pipe write end dies with KWin, so the thread sees EOF and exits.
            reader_thread.join(5)
        if kwin_log is not None:
            kwin_log.close()
        if wm is not None and dbus is not None:
            check("wayland teardown: own editors/KWin/private dbus reaped, journal reader stopped",
                  bool(reaped) and all(reaped) and not reader_thread.is_alive(),
                  f"{sum(reaped)}/{len(reaped)} reaped, reader alive={reader_thread.is_alive()}")
        if runtime is not None:
            shutil.rmtree(runtime, ignore_errors=True)
        private_desktop.release(dbus_sockdir)


def scenario_wayland_nested(root, env, probe):
    """Physical keyboard input for a Wayland client: the compositor is a
    NESTED kwin_wayland hosted by a private Xvfb, so the real key events are
    injected into the OUTER X display of that host — never into the client's
    own Xwayland — and travel the genuine path X server → KWin input
    translation → wayland seat → focused client."""
    print("== Wayland nested on Xvfb: physical input through the outer X display ==", flush=True)
    host = dict(env, QT_QPA_PLATFORM="xcb")
    editors = []
    display = None
    dbus = None
    dbus_sockdir = None
    wm = None
    log = None
    runtime = None
    try:
        log = (root / "xvfb-nested.log").open("w+b")
        runtime = Path(tempfile.mkdtemp(prefix="nppvm-nest-", dir="/tmp"))
        runtime.chmod(0o700)
        display = private_desktop.spawn([XVFB_BIN, "-displayfd", "1", "-screen", "0", "1400x900x24", "-nolisten", "tcp", "-noreset"],
            stdout=subprocess.PIPE, stderr=log, env=host)
        number = display.stdout.readline() if select.select([display.stdout], [], [], 10)[0] else b""
        number = private_desktop.valid_display_number(number)
        if number is None:
            # Zero is rejected here exactly as for the first Xvfb — :0 is the
            # real desktop; the Xvfb that reported it is reaped by the
            # finally below before any bus or compositor is ever started.
            raise RuntimeError("nested-host Xvfb did not start on a nonzero private display")
        host["DISPLAY"] = ":" + number
        dbus, address, dbus_pid, dbus_sockdir = start_dbus(host, root)
        wl = dict(host, XDG_SESSION_TYPE="wayland", LIBGL_ALWAYS_SOFTWARE="1", QT_QUICK_BACKEND="software",
                  KWIN_COMPOSE="Q", GALLIUM_DRIVER="llvmpipe", NO_AT_BRIDGE="1",
                  QT_LOGGING_RULES="*.debug=true",
                  XDG_RUNTIME_DIR=str(runtime), DBUS_SESSION_BUS_ADDRESS=address)
        wl.pop("LD_PRELOAD", None)
        wl.pop("LD_LIBRARY_PATH", None)
        socket = "npp-vm-nest"
        script = root / "vmobs-nested.js"
        script.write_text(SCRIPT)
        wm = private_desktop.spawn(["kwin_wayland", "--x11-display", host["DISPLAY"],
                               "--width", "1280", "--height", "800",
                               "--no-lockscreen", "--no-global-shortcuts", "--no-kactivities",
                               "--socket", socket], env=wl, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        observer_output = []

        def reader():
            for line in wm.stdout:
                observer_output.append(line.decode(errors="replace"))

        reader_thread = threading.Thread(target=reader, daemon=True)
        reader_thread.start()

        def poll(stage=None, pid=None):
            kwin_observe(wl, script, str(time.monotonic_ns() % 100000))
            time.sleep(0.6)
            needle = "pid=%d " % pid if pid else None
            for line in reversed(observer_output):
                marker = line.find("VMOBS ")
                if marker < 0:
                    continue
                if needle is not None and needle not in line:
                    continue
                return line[marker:]
            return None

        deadline = time.monotonic() + 12
        while not (runtime / socket).is_socket():
            if time.monotonic() > deadline or wm.poll() is not None:
                raise RuntimeError("nested KWin Wayland compositor startup failed")
            time.sleep(.05)
        wle = dict(wl, WAYLAND_DISPLAY=socket, QT_QPA_PLATFORM="wayland")
        wle.pop("DISPLAY", None)
        disp = host["DISPLAY"]

        editor, elog = run_editor(wle, "physical", root, probe)
        editors.append(editor)
        time.sleep(3)
        # Focus inside the compositor belongs to the editor once the host
        # window of the nested KWin itself is active on the outer X display.
        activate_editor(host, "KWin")
        time.sleep(0.5)
        xtst_press(disp, "F11")
        state, entered = await_state(lambda: poll("physical", editor.pid), "fullScreen=true", timeout=14)
        check("wayland physical F11: fullscreen entered through real key input", entered,
              (state or "no observer line")[:110])
        xtst_press(disp, "F11")
        state, exited = await_state(lambda: poll("physical", editor.pid), "fullScreen=false", timeout=14)
        check("wayland physical F11 again: fullscreen exited with the menu hidden", exited,
              (state or "no observer line")[:110])
        xtst_press(disp, "F12")
        state, pinned = await_state(lambda: poll("physical", editor.pid), "keepAbove=true", timeout=14)
        check("wayland physical F12: post-it entered and pinned through real key input", pinned,
              (state or "no observer line")[:110])
        xtst_press(disp, "F12")
        state, unpinned = await_state(lambda: poll("physical", editor.pid), "keepAbove=false", timeout=16)
        check("wayland physical F12 again: post-it left and pin restored", unpinned,
              (state or "no observer line")[:110])
        editor.terminate()
        try:
            editor.wait(4)
        except subprocess.TimeoutExpired:
            editor.kill()
            editor.wait()

        editor, elog = run_editor(wle, "corekeys", root, probe)
        editors.append(editor)
        time.sleep(3)
        activate_editor(host, "KWin")
        time.sleep(0.4)
        for key in ("a", "b", "c"):
            xtst_press(disp, key)
        time.sleep(1.2)
        xtst_press(disp, "Control_L", "z")
        time.sleep(1.2)
        xtst_press(disp, "Control_L", "y")
        time.sleep(1.2)
        xtst_press(disp, "Control_L", "n")
        time.sleep(1.5)
        editor.terminate()
        try:
            editor.wait(4)
        except subprocess.TimeoutExpired:
            editor.kill()
            editor.wait()
        keylines = re.findall(r"STAGE corekeys LEN=(\d+) TABS=(\d+)",
                              open(elog.name, encoding="utf-8", errors="replace").read())
        lengths = [int(x[0]) for x in keylines]
        tabcounts = [int(x[1]) for x in keylines]
        grown = any(n >= 3 for n in lengths)
        shrunk = any(n == 0 for n in lengths[lengths.index(max(lengths)):]) if grown and max(lengths) >= 3 else False
        regrown = (0 in lengths and any(n >= 3 for n in lengths[lengths.index(0):])) if lengths else False
        newtab = max(tabcounts) >= 2 if tabcounts else False
        check("wayland physical corekeys: typing + Ctrl+Z + Ctrl+Y + Ctrl+N through real input",
              grown and shrunk and regrown and newtab, f"len {lengths[-8:]} tabs {tabcounts[-6:]}")
    finally:
        reaped = [stop(editor) for editor in editors]
        if wm is not None:
            reaped.append(stop(wm))
        if dbus is not None:
            reaped.append(stop(dbus))
        if display is not None:
            reaped.append(stop(display))
        if log is not None:
            log.close()
        if runtime is not None:
            shutil.rmtree(runtime, ignore_errors=True)
        private_desktop.release(dbus_sockdir)
        check("wayland nested teardown: own editors/KWin/dbus/Xvfb reaped",
              all(reaped), f"{sum(reaped)}/{len(reaped)} reaped")


def main():
    scratch = work / "view-modes-compositor"
    scratch.mkdir(parents=True, exist_ok=True)
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
    with tempfile.TemporaryDirectory(prefix="vmcomp-", dir=scratch) as temp:
        root = Path(temp)
        # The whole test lives in the common prepared environment: private
        # HOME and all XDG directories before any compositor exists (the
        # compositor must never read the user's kwinrc or outputs config),
        # private runtime, scrubbed session pointers. Each scenario starts
        # and reaps its own real private bus on top.
        # The external build can fail before the first scenario starts; the
        # prepared runtime (and bus when present) are owned from the moment
        # prepare() returns, so the try opens immediately after it.
        runtime = None
        harness_bus = None
        try:
            env, runtime, harness_bus = private_desktop.prepare(root, with_bus=False)
            env.update(QT_QPA_PLATFORMTHEME="generic")
            subprocess.run([preview / "run.sh", "--build-only"], env=env, check=True)
            scintilla = preview.parent / "scintilla"
            probe = root / "libvm-probe.so"
            subprocess.run(["c++", "-std=c++17", "-fPIC", "-shared", "-Wall", "-Wextra", "-DSCINTILLA_QT=1",
                            "-I" + str(scintilla / "qt/ScintillaEditBase"), "-I" + str(scintilla / "include"),
                            "-I" + str(scintilla / "src"), "-I" + str(preview.parent / "PowerEditor/src"),
                            str(preview / "tests/view-modes-compositor.cpp"), "@" + str(work / "qt-widgets.flags"),
                            "-o", probe], env=env, check=True)
            pinbin = root / "vm-x11-pin"
            subprocess.run(["c++", "-std=c++17", "-O2", "-o", str(pinbin),
                            str(preview / "tests/vm-x11-pin.c"), "-lxcb"], env=env, check=True)
            scenario_x11(root, env, probe, pinbin)
            scenario_wayland(root, env, probe)
            scenario_wayland_nested(root, env, probe)
        finally:
            private_desktop.stop(harness_bus)
            if runtime is not None:
                import shutil as _shutil
                _shutil.rmtree(runtime, ignore_errors=True)
    if failures:
        print("FAIL view-modes-compositor:", failures, flush=True)
        return 1
    print("PASS view-modes-compositor: real KWin state matches every display mode on X11 and Wayland", flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
