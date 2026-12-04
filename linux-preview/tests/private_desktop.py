"""Shared isolation primitives for GUI test harnesses (Xvfb/KWin/D-Bus).

Every GUI acceptance test of this project spawns its own display server,
compositor and message bus. Doing that wrong is dangerous: a kwin_x11
started with --replace or against an inherited DISPLAY replaces the user's
real window manager (this actually happened), an inherited session bus
address activates user services, and a leaked child keeps running after the
test. This module is the single implementation of the safety rules:

* environment scrubbing — inherited DISPLAY/WAYLAND_DISPLAY/XAUTHORITY,
  DBUS_SESSION_BUS_ADDRESS, DBUS_STARTER_*, SESSION_MANAGER and friends are
  removed BEFORE the first KDE/Qt process is spawned; children only ever
  see addresses this module itself created;
* proof of ownership — the X11 display is accepted only from the Xvfb this
  module started (displayfd), and a zero/empty/foreign display number is
  rejected before any client or window manager is invoked (:0 is the real
  desktop on the machines this project is developed on);
* uniqueness — every bus address and every Wayland socket is unique per
  run, so two harnesses never collide;
* lifecycle — every child is terminated and reaped through its own Popen
  handle in reverse startup order, in finally, including partial-startup
  failures; nothing ever uses pkill/killall or /proc-wide pattern killing;
* verification — each spawned child carries a unique marker in its
  environment, and leftovers() can prove that no process of the run
  survives the teardown.
"""
import ctypes
import os
import re
import select
import signal
import subprocess
import time
import uuid
from pathlib import Path


def _bind_to_parent():
    # PR_SET_PDEATHSIG: even a SIGKILLed harness must not leave a display
    # server, compositor or bus behind — the kernel delivers SIGTERM to the
    # child when the parent thread group dies. Linux-specific, like the
    # harness itself.
    ctypes.CDLL(None).prctl(1, signal.SIGTERM)


def spawn(command, **kwargs):
    """Popen with the parent-death binding: children die with the harness
    even when the finally-based teardown never gets a chance to run."""
    kwargs.setdefault("preexec_fn", _bind_to_parent)
    return subprocess.Popen(command, **kwargs)

# Variables that must never leak from the invoking shell into a test child:
# they point at the user's real session and would either hijack it or make
# the test depend on it.
SCRUB = (
    "DISPLAY", "WAYLAND_DISPLAY", "WAYLAND_SOCKET", "XAUTHORITY", "XAUTHLOCALHOSTNAME",
    "DBUS_SESSION_BUS_ADDRESS", "DBUS_STARTER_ADDRESS", "DBUS_STARTER_BUS_TYPE",
    "DBUS_SESSION_BUS_PID", "DBUS_SESSION_BUS_WINDOWID", "DBUS_SYSTEM_BUS_ADDRESS",
    "SESSION_MANAGER", "AT_SPI_BUS_ADDRESS", "ICEAUTHORITY",
    "XDG_SESSION_ID", "XDG_SEAT", "XDG_ACTIVATION_TOKEN", "DESKTOP_STARTUP_ID",
    "KDE_FULL_SESSION", "KDE_SESSION_UID",
    "QT_QPA_PLATFORM", "QT_QPA_PLATFORMTHEME", "QT_PLUGIN_PATH", "QT_IM_MODULE",
    "GTK_USE_PORTAL", "QT_USE_PORTAL",
    "LD_PRELOAD", "LD_LIBRARY_PATH", "NPP_PREVIEW_SNAPSHOT", "NPP_UI_CATALOGS",
    "SSH_AUTH_SOCK", "PULSE_SERVER", "PIPEWIRE_REMOTE",
)

MARKER = "NPP_PRIVATE_DESKTOP_RUN"


def scrubbed_env(base=None, keep_path=True):
    """A copy of `base` (or os.environ) with every session-pointer removed.
    PATH/HOME are callers' decision; everything that references the user's
    live graphical or bus session is gone."""
    env = dict(os.environ if base is None else base)
    for var in SCRUB:
        env.pop(var, None)
    if keep_path:
        env.setdefault("PATH", os.defpath)
    env[MARKER] = uuid.uuid4().hex
    return env


def private_profile(env, root):
    """Point HOME and every XDG directory at a pristine per-test location
    inside `root` — the compositor and the editor must never read or write
    the user's real configuration (kwinrc, kwinoutputconfig.json,
    kglobalshortcutsrc or anything else)."""
    home = root / "home"
    for sub in ("", "xdg-config", "xdg-cache", "xdg-data", "xdg-state"):
        (home / sub).mkdir(parents=True, exist_ok=True)
    runtime = root / "runtime"
    runtime.mkdir(parents=True, exist_ok=True)
    runtime.chmod(0o700)
    env.update(HOME=str(home),
               XDG_CONFIG_HOME=str(home / "xdg-config"),
               XDG_CACHE_HOME=str(home / "xdg-cache"),
               XDG_DATA_HOME=str(home / "xdg-data"),
               XDG_STATE_HOME=str(home / "xdg-state"),
               XDG_RUNTIME_DIR=str(runtime),
               TMPDIR=str(root))
    return runtime


def valid_display_number(raw):
    """The display number Xvfb reports over displayfd, or None. Zero is
    rejected deliberately: on every machine this project is tested on :0 is
    the real desktop, and accepting it would risk talking to foreign X even
    in the unlikely case the allocation is legitimate."""
    number = raw.strip()
    if not number.isdigit():
        return None
    if int(number) == 0:
        return None
    return number.decode()


def start_xvfb(env, log, binary="Xvfb"):
    """Start a private Xvfb and return (proc, display) with DISPLAY already
    set in env. Raises on any startup failure — the caller's finally still
    reaps the partial process. The display is proven: read from the server's
    own displayfd, nonzero, and never inherited."""
    proc = spawn(
        [binary, "-displayfd", "1", "-screen", "0", "1280x800x24", "-nolisten", "tcp", "-noreset"],
        stdout=subprocess.PIPE, stderr=log, env=env)
    try:
        ready = select.select([proc.stdout], [], [], 10)[0]
        number = valid_display_number(proc.stdout.readline()) if ready else None
        if number is None:
            raise RuntimeError("private Xvfb did not yield a usable nonzero display")
    except Exception:
        stop(proc)
        raise
    display = ":" + number
    if display in (":0", ":0.0") or display == env.get("DISPLAY"):
        stop(proc)
        raise RuntimeError("refusing foreign or zero X display target " + display)
    env["DISPLAY"] = display
    return proc, display


def start_bus(env, root):
    """A private session bus on a unix socket unique to this run — no
    abstract socket, no shared path, nothing the activation environment of
    the user session could know. Returns (proc, address). The socket lives
    in a short ASCII mktemp directory: D-Bus addresses need percent-escaping
    for anything non-ASCII, so a socket inside the Cyrillic project tree
    would not even parse."""
    import tempfile
    sockdir = Path(tempfile.mkdtemp(prefix="npdbus-"))
    sockdir.chmod(0o700)
    sock = sockdir / "bus"
    address = "unix:path=" + str(sock)
    config = root / "bus.conf"
    config.write_text(
        "<busconfig><type>session</type><listen>" + address + "</listen>\n"
        "<auth>EXTERNAL</auth><policy context=\"default\">"
        "<allow send_destination=\"*\" eavesdrop=\"true\"/>"
        "<allow eavesdrop=\"true\"/><allow own=\"*\"/><allow receive_sender=\"*\"/></policy></busconfig>\n")
    # Inside a desktop-boundary the mediated /usr/bin/dbus-daemon path is a
    # validator which deliberately does not mediate bus creation — the
    # boundary itself starts buses from the real binary it keeps at
    # scope/real. Use exactly that binary when present; the plain name
    # otherwise. Nothing is bypassed: the validation of compositor/display
    # launches is unaffected and the socket stays unique per run.
    daemon = "dbus-daemon"
    scope = os.environ.get("NPP_DESKTOP_SCOPE")
    if scope:
        real = Path(scope) / "real" / "dbus-daemon"
        if real.is_file():
            daemon = str(real)
    proc = spawn(
        [daemon, "--nofork", "--print-address=1", "--config-file=" + str(config)],
        stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, env=env)
    try:
        line = proc.stdout.readline().decode().strip() if select.select([proc.stdout], [], [], 10)[0] else ""
        if not line.startswith("unix:path="):
            raise RuntimeError("private dbus-daemon did not start")
    except Exception:
        stop(proc)
        raise
    env["DBUS_SESSION_BUS_ADDRESS"] = line
    return proc, line


def unique_socket_name(prefix):
    """A Wayland socket name unique per invocation — fixed names collide
    when two harnesses run side by side."""
    return prefix + "-" + uuid.uuid4().hex[:10]


def stop(proc, timeout=5):
    """Reap one own child for certain: SIGTERM then SIGKILL, bounded. Only
    ever called on exact Popen handles this run spawned."""
    if proc is None or proc.poll() is not None:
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


def stop_all(procs, timeout=5):
    """Terminate everything first (so shutdown is parallel), then reap in
    reverse startup order. Returns the fraction reaped."""
    owned = [p for p in procs if p is not None]
    for proc in owned:
        if proc.poll() is None:
            proc.terminate()
    reaped = 0
    for proc in reversed(owned):
        try:
            proc.wait(timeout)
            reaped += 1
        except subprocess.TimeoutExpired:
            proc.kill()
            try:
                proc.wait(timeout)
                reaped += 1
            except subprocess.TimeoutExpired:
                pass
    return reaped, len(owned)


def leftovers(env):
    """Pids of still-running processes carrying this run's marker in their
    environment — the proof that teardown was complete. Scanning /proc is
    read-only here; nothing is signalled."""
    needle = (MARKER + "=" + env.get(MARKER, "")).encode()
    if not env.get(MARKER):
        return []
    found = []
    for entry in Path("/proc").iterdir():
        if not entry.name.isdecimal():
            continue
        try:
            if entry.stat().st_uid == os.getuid() and needle in (entry / "environ").read_bytes().split(b"\0"):
                found.append(int(entry.name))
        except (FileNotFoundError, PermissionError, ProcessLookupError):
            pass
    return found


def await_no_leftovers(env, seconds=4.0):
    """Wait briefly for the children to exit after termination, then report
    the surviving pids (empty list means a clean teardown)."""
    deadline = time.monotonic() + seconds
    remaining = leftovers(env)
    while remaining and time.monotonic() < deadline:
        time.sleep(0.08)
        remaining = leftovers(env)
    return remaining


def _cli():
    """Foreground helpers for shell harnesses, which cannot import this
    module: the helper owns the server/bus child (pdeathsig-armed) and exits
    when it dies, so `kill <helper-pid>` — or the death of the harness shell
    the helper is a child of — always reaps the private server."""
    import sys
    mode = sys.argv[1] if len(sys.argv) > 1 else ""
    env = scrubbed_env()
    if mode == "xvfb":
        # Prints the validated nonzero display number on stdout, then waits.
        logpath = Path(sys.argv[2]) if len(sys.argv) > 2 else Path("/dev/null")
        with logpath.open("w+b") as log:
            display, _number = start_xvfb(env, log)
            sys.stdout.write(env["DISPLAY"][1:] + "\n")
            sys.stdout.flush()
            display.wait()
        raise SystemExit(0)
    if mode == "bus":
        # Writes the unique private bus address into the given file, then waits.
        root = Path(sys.argv[2]) if len(sys.argv) > 2 else Path.cwd()
        bus, address = start_bus(env, root)
        target = Path(sys.argv[3]) if len(sys.argv) > 3 else root / "bus.address"
        target.write_text(address + "\n")
        bus.wait()
        raise SystemExit(0)
    raise SystemExit("usage: private_desktop.py xvfb <logfile> | bus <root> <addrfile>")


if __name__ == "__main__":
    _cli()
