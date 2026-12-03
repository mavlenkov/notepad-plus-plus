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
               NPP_VM_DEBUG="1",
               HOME=str(home), XDG_CONFIG_HOME=str(home / "xdg-config"),
               XDG_DATA_HOME=str(home / "xdg-data"), XDG_CACHE_HOME=str(home / "xdg-cache"))
    import shutil as _shutil
    logdir = os.environ.get("VM_LOGDIR")
    if os.environ.get("VM_LOGDIR"):
        log = open(os.path.join(os.environ["VM_LOGDIR"], f"editor-{stage}.log"), "wb")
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
        active = subprocess.run(["xprop", "-root", "_NET_ACTIVE_WINDOW"], env=env,
                                capture_output=True, text=True, timeout=5).stdout
        m = re.search(r"window id # (0x[0-9a-fA-F]+)", active)
        pre = inside = after = ""
        if m and m.group(1) != "0x0":
            wid = m.group(1)
            subprocess.run(["xdotool", "windowactivate", str(int(wid, 16))], env=env, capture_output=True, timeout=5)
            deadline = time.monotonic() + 3
            while time.monotonic() < deadline:
                subprocess.run([str(pinbin), wid], env=env, capture_output=True, timeout=5)
                time.sleep(0.5)
                pre = xprop_state(env) or ""
                if "_NET_WM_STATE_ABOVE" in pre:
                    break
        time.sleep(4.5)  # probe enters the mode at ~4s of its own clock
        inside = xprop_state(env) or ""
        time.sleep(9.5)  # probe leaves the mode at ~12s
        after = xprop_state(env) or ""
        editor.terminate()
        try:
            editor.wait(4)
        except subprocess.TimeoutExpired:
            editor.kill()
            editor.wait()
        check("x11 pinmode: external pin true before / inside / after post-it",
              "_NET_WM_STATE_ABOVE" in pre and "_NET_WM_STATE_ABOVE" in inside and "_NET_WM_STATE_ABOVE" in after,
              f"pre={'ABOVE' in pre} inside={'ABOVE' in inside} after={'ABOVE' in after}")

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
        active = subprocess.run(["xprop", "-root", "_NET_ACTIVE_WINDOW"], env=env,
                                capture_output=True, text=True, timeout=5).stdout
        m = re.search(r"window id # (0x[0-9a-fA-F]+)", active)
        pinned = ""
        if m and m.group(1) != "0x0":
            wid = m.group(1)
            # KWin honors the external client message reliably only once the
            # window has been genuinely activated in its focus chain — exactly
            # what a user clicking the window manager's own menu causes. The
            # activation plus repeated attempts mirror that real interaction.
            subprocess.run(["xdotool", "windowactivate", str(int(wid, 16))], env=env,
                           capture_output=True, timeout=5)
            pin_deadline = time.monotonic() + 8
            while time.monotonic() < pin_deadline:
                subprocess.run([str(pinbin), wid], env=env, capture_output=True, timeout=5)
                time.sleep(0.6)
                state = xprop_state(env) or ""
                if "_NET_WM_STATE_ABOVE" in state:
                    pinned = state
                    break
        # the probe then opens the menu, reads CHECKED and clicks once
        deadline = time.monotonic() + 18
        unpinned = ""
        while time.monotonic() < deadline:
            state = xprop_state(env) or ""
            if pinned and "_NET_WM_STATE_ABOVE" not in state:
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
                              ("alwaysontop", "keepAbove=true"),
                              ("postit", "keepAbove=true"),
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
            check(label, ok, (state or "no VMOBS line").strip()[:130])
            if not ok:
                qprobe = subprocess.run(["qdbus", "org.kde.KWin", "/Scripting"], env=wl,
                                        capture_output=True, text=True, timeout=5)
                print("  scripting iface:", qprobe.stdout[:150].replace("\n", " | "), qprobe.stderr[:100], flush=True)
                drain()
                tail = "".join(observer_output[-8:])[:400]
                print("  compositor output tail:", tail, flush=True)
            if stage == "distractionfree" and state is not None:
                check("wayland distractionfree: keep-above through the KWin runner integration",
                      "keepAbove=true" in state)

        # One user click pins, the repeated click removes the pin again.
        editor, elog = run_editor(wle, "alwaystoggle", root, probe)
        editors.append(editor)
        state, matched = await_state(lambda: poll("alwaystoggle"), "keepAbove=true")
        mid = matched
        state2, matched2 = await_state(lambda: poll("alwaystoggle"), "keepAbove=false", timeout=18)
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
        state, matched = await_state(lambda: poll("reflect"), "keepAbove=true")
        state2, matched2 = await_state(lambda: poll("reflect"), "keepAbove=false", timeout=20)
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
        state, pair_off = await_state(lambda: poll("pinpair"), "keepAbove=false")
        time.sleep(5.5) # the third single click at +5s
        state, third_on = await_state(lambda: poll("pinpair"), "keepAbove=true", timeout=16)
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
        pinscript = root / "vm-pinmode.js"
        pinscript.write_text(
            "(function(){var cs=workspace.clientList?workspace.clientList():workspace.windowList();"
            "for(var i=0;i<cs.length;i++){var c=cs[i];"
            "if(c.caption.indexOf('[vm-pinmode]')>=0){c.keepAbove=true;print('VMPIN pinned '+c.caption);}}})();\n")
        editor, elog = run_editor(wle, "pinmode", root, probe)
        editors.append(editor)
        time.sleep(1.2)
        subprocess.run(["qdbus", "org.kde.KWin", "/Scripting", "org.kde.kwin.Scripting.loadScript",
                        str(pinscript), "vmpinmode"], env=wl, capture_output=True, timeout=8)
        subprocess.run(["qdbus", "org.kde.KWin", "/Scripting", "org.kde.kwin.Scripting.start"],
                       env=wl, capture_output=True, timeout=8)
        state, pre = await_state(lambda: poll("pinmode"), "keepAbove=true")
        time.sleep(3.5)  # probe enters post-it at ~4s of its clock
        state, inside = await_state(lambda: poll("pinmode"), "keepAbove=true")
        time.sleep(9)    # probe leaves it again at ~12s
        state, after = await_state(lambda: poll("pinmode"), "keepAbove=true", timeout=14)
        editor.terminate()
        try:
            editor.wait(4)
        except subprocess.TimeoutExpired:
            editor.kill()
            editor.wait()
        check("wayland pinmode: external pin true before / inside / after post-it",
              pre and inside and after, f"pre={pre} inside={inside} after={after}")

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
    wm = None
    log = (root / "xvfb-nested.log").open("w+b")
    runtime = Path(tempfile.mkdtemp(prefix="nppvm-nest-", dir="/tmp"))
    runtime.chmod(0o700)
    try:
        display = subprocess.Popen(
            [XVFB_BIN, "-displayfd", "1", "-screen", "0", "1400x900x24", "-nolisten", "tcp", "-noreset"],
            stdout=subprocess.PIPE, stderr=log, env=host)
        number = display.stdout.readline().strip() if select.select([display.stdout], [], [], 10)[0] else b""
        if not number.isdigit():
            raise RuntimeError("nested-host Xvfb did not start")
        host["DISPLAY"] = ":" + number.decode()
        dbus, address, dbus_pid = start_dbus(host)
        wl = dict(host, XDG_SESSION_TYPE="wayland", LIBGL_ALWAYS_SOFTWARE="1", QT_QUICK_BACKEND="software",
                  KWIN_COMPOSE="Q", GALLIUM_DRIVER="llvmpipe", NO_AT_BRIDGE="1",
                  QT_LOGGING_RULES="*.debug=true",
                  XDG_RUNTIME_DIR=str(runtime), DBUS_SESSION_BUS_ADDRESS=address)
        wl.pop("LD_PRELOAD", None)
        wl.pop("LD_LIBRARY_PATH", None)
        socket = "npp-vm-nest"
        script = root / "vmobs-nested.js"
        script.write_text(SCRIPT)
        wm = subprocess.Popen(["kwin_wayland", "--x11-display", host["DISPLAY"],
                               "--width", "1280", "--height", "800",
                               "--no-lockscreen", "--no-global-shortcuts", "--no-kactivities",
                               "--socket", socket], env=wl, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        observer_output = []

        def reader():
            for line in wm.stdout:
                observer_output.append(line.decode(errors="replace"))

        reader_thread = threading.Thread(target=reader, daemon=True)
        reader_thread.start()

        def poll(stage=None):
            kwin_observe(wl, script, str(time.monotonic_ns() % 100000))
            time.sleep(0.6)
            tag = "[vm-%s]" % stage if stage else None
            for line in reversed(observer_output):
                marker = line.find("VMOBS ")
                if marker < 0:
                    continue
                if tag is not None and tag not in line:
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
        state, entered = await_state(lambda: poll("physical"), "fullScreen=true", timeout=14)
        check("wayland physical F11: fullscreen entered through real key input", entered,
              (state or "no observer line")[:110])
        xtst_press(disp, "F11")
        state, exited = await_state(lambda: poll("physical"), "fullScreen=false", timeout=14)
        check("wayland physical F11 again: fullscreen exited with the menu hidden", exited,
              (state or "no observer line")[:110])
        xtst_press(disp, "F12")
        state, pinned = await_state(lambda: poll("physical"), "keepAbove=true", timeout=14)
        check("wayland physical F12: post-it entered and pinned through real key input", pinned,
              (state or "no observer line")[:110])
        xtst_press(disp, "F12")
        state, unpinned = await_state(lambda: poll("physical"), "keepAbove=false", timeout=16)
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
        log.close()
        shutil.rmtree(runtime, ignore_errors=True)
        check("wayland nested teardown: own editors/KWin/dbus/Xvfb reaped",
              bool(reaped) and all(reaped), f"{sum(reaped)}/{len(reaped)} reaped")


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
        pinbin = root / "vm-x11-pin"
        subprocess.run(["c++", "-std=c++17", "-O2", "-o", str(pinbin),
                        str(preview / "tests/vm-x11-pin.c"), "-lxcb"], env=env, check=True)
        if not os.environ.get("VM_ONLY_WAYLAND"):
            scenario_x11(root, env, probe, pinbin)
        if not os.environ.get("VM_ONLY_X11"):
            scenario_wayland(root, env, probe)
            scenario_wayland_nested(root, env, probe)
    if failures:
        print("FAIL view-modes-compositor:", failures, flush=True)
        return 1
    print("PASS view-modes-compositor: real KWin state matches every display mode on X11 and Wayland", flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
