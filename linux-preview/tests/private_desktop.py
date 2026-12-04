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
    # The parent's deferral is never part of the child's contract: a spawn
    # inside a deferred_signals window inherits the blocked mask through
    # fork/exec, which would neuter the very SIGTERM the parent-death
    # binding and ordinary teardown rely on. Exec with a working mask.
    signal.pthread_sigmask(signal.SIG_UNBLOCK, {signal.SIGTERM, signal.SIGINT})


def spawn(command, **kwargs):
    """Popen with the parent-death binding: children die with the harness
    even when the finally-based teardown never gets a chance to run."""
    kwargs.setdefault("preexec_fn", _bind_to_parent)
    return subprocess.Popen(command, **kwargs)


import contextlib


@contextlib.contextmanager
def deferred_signals():
    """SIGTERM/SIGINT stay pending for the width of the block. Use it around
    every acquire-and-register sequence (spawn + appending the handle to the
    owner's list) so a signal can never land in the window where the child
    exists but its handle is not yet owned by the finally teardown. The
    signal is not swallowed: it is delivered the moment the block ends,
    when every acquired handle is already registered."""
    import threading
    if threading.current_thread() is not threading.main_thread():
        yield
        return
    previous = signal.pthread_sigmask(signal.SIG_BLOCK, {signal.SIGTERM, signal.SIGINT})
    try:
        yield
    finally:
        # Exactly the mask the caller had — never a blind unblock, so a
        # nested block or an intentionally masked section survives intact.
        signal.pthread_sigmask(signal.SIG_SETMASK, previous)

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

SHELL_SCRUB = tuple(var for var in SCRUB if not var.startswith(("LD_", "NPP_")))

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
    # The runtime dir holds unix sockets (the Wayland socket is bound inside
    # it), and unix socket paths are limited to ~108 bytes — the Cyrillic
    # project tree is far too long. A short unique /tmp directory, mode 0700,
    # is just as private; the caller removes it in finally.
    import tempfile
    runtime = Path(tempfile.mkdtemp(prefix="npprt-", dir="/tmp"))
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


def free_display_base():
    """First apparently-free nonzero display number at/above a randomized
    nonzero base. Only a hint: the authoritative allocation is Xvfb's own
    atomic bind, but starting clear of obvious collisions saves retries."""
    base = 64 + (os.getpid() + int(uuid.uuid4().hex[:4], 16)) % 8000
    number = base
    while Path("/tmp/.X11-unix/X" + str(number)).exists():
        number += 1
    return number


def start_xvfb(env, log, binary="Xvfb"):
    """Start a private Xvfb and return (proc, display) with DISPLAY already
    set in env. The display is assigned explicitly and never zero: on an
    empty X namespace Xvfb's own scan would otherwise hand out :0 — the real
    desktop on machines this project is developed on. Xvfb accepts an
    explicit display together with -displayfd: it binds that number (or the
    next free one above it, which is the collision protection between
    concurrent harnesses) and reports the truth on the fd. The reported
    number is validated nonzero before any client or WM is invoked. Raises
    on any startup failure — the caller's finally still reaps the partial
    process."""
    errors = []
    for _attempt in range(4):
        candidate = str(free_display_base())
        proc = spawn(
            [binary, ":" + candidate, "-displayfd", "1", "-screen", "0", "1280x800x24",
             "-nolisten", "tcp", "-noreset"],
            stdout=subprocess.PIPE, stderr=log, env=env)
        try:
            ready = select.select([proc.stdout], [], [], 10)[0]
            number = valid_display_number(proc.stdout.readline()) if ready else None
            if number is None:
                raise RuntimeError("no usable nonzero display on displayfd")
            display = ":" + number
            if display in (":0", ":0.0") or display == env.get("DISPLAY"):
                raise RuntimeError("refusing foreign or zero X display target " + display)
            env["DISPLAY"] = display
            return proc, display
        except BaseException as exc:
            # BaseException on purpose: a SIGTERM-driven SystemExit must not
            # leave the half-started server running either.
            errors.append(str(exc))
            stop(proc)
            if not isinstance(exc, Exception):
                raise
    raise RuntimeError("private Xvfb did not yield a usable nonzero display: " + "; ".join(errors))


def start_bus(env, root, runtime=None):
    """A private session bus on a unix socket unique to this run — no
    abstract socket, no shared path, nothing the activation environment of
    the user session could know. Returns (proc, address). The socket lives
    inside the already-created short private runtime dir when one is passed
    (its owner removes both together); the fallback is a short ASCII mktemp
    directory in /tmp — never in the caller's TMPDIR, which may be long or
    Cyrillic, because D-Bus addresses need percent-escaping for anything
    non-ASCII and unix socket paths are limited to ~108 bytes."""
    import tempfile
    if runtime is not None:
        sockdir = Path(runtime)
    else:
        sockdir = Path(tempfile.mkdtemp(prefix="npdbus-", dir="/tmp"))
        sockdir.chmod(0o700)
    sock = sockdir / "bus"
    address = "unix:path=" + str(sock)
    config = root / "bus.conf"
    config.write_text(
        "<busconfig><type>session</type><listen>" + address + "</listen>\n"
        "<auth>EXTERNAL</auth><policy context=\"default\">"
        "<allow send_destination=\"*\" eavesdrop=\"true\"/>"
        "<allow eavesdrop=\"true\"/><allow own=\"*\"/><allow receive_sender=\"*\"/></policy></busconfig>\n")
    proc = spawn(
        ["dbus-daemon", "--nofork", "--print-address=1", "--config-file=" + str(config)],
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


def prepare(root, base=None, with_bus=True):
    """The one initialization applied to the actually-executed test path
    BEFORE any Xvfb/compositor/bus/editor process exists: a scrubbed
    environment (no inherited display, bus or session pointers), private
    HOME and all XDG directories inside `root`, a private runtime dir, and —
    unless with_bus=False — one real private session bus without service
    directories. Returns (env, runtime, bus-or-None); the caller stops the
    bus in finally through stop()/stop_all() and removes the short private
    runtime dir (shutil.rmtree(runtime)) — processes AND temporary sockets
    must be gone on the normal path and on every error path. Editor
    profiles may still
    override the XDG homes per profile — the shared runtime dir and bus
    address must survive that override, because they belong to the harness,
    not to any single editor instance."""
    env = scrubbed_env(base)
    runtime = private_profile(env, root)
    bus = None
    if with_bus:
        try:
            bus, _address = start_bus(env, root, runtime=runtime)
        except Exception:
            # Partial startup must not leak the owned runtime either.
            release(runtime)
            raise
    return env, runtime, bus


def release(runtime):
    """Remove exactly the short private runtime dir this module created —
    never a pattern, never anything else. Safe on None and on paths that do
    not belong to this module (a no-op then)."""
    if runtime is None:
        return
    import shutil
    path = Path(runtime)
    if path.name.startswith(("npprt-", "npdbus-")) and path.parent == Path("/tmp"):
        shutil.rmtree(path, ignore_errors=True)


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


def _term_exit(signum, _frame):
    # Signals must pass through the finally-based cleanup below — the
    # default SIGTERM action would kill the helper instantly and leak the
    # private runtime dir it owns.
    raise SystemExit(128 + signum)


def _install_signal_cleanup():
    signal.signal(signal.SIGTERM, _term_exit)
    signal.signal(signal.SIGINT, _term_exit)


def _cli():
    """Foreground helpers for shell harnesses, which cannot import this
    module: the helper owns the server/bus child (pdeathsig-armed) plus the
    private runtime dir it created, and cleans both up on every exit path —
    normal end, startup failure, SIGTERM/SIGINT (handled into SystemExit so
    the finally runs), or its own death (pdeathsig reaps the children)."""
    import sys
    mode = sys.argv[1] if len(sys.argv) > 1 else ""
    env = scrubbed_env()
    _install_signal_cleanup()
    if mode == "xvfb":
        # Prints the validated nonzero display number on stdout, then waits.
        logpath = Path(sys.argv[2]) if len(sys.argv) > 2 else Path("/dev/null")
        # The server itself — not only its future clients — runs inside the
        # private profile: HOME and the XDG directories must never be the
        # real desktop ones, whoever invoked the harness.
        profile_root = logpath.resolve().parent if str(logpath) != "/dev/null" else Path.cwd()
        runtime = None
        server = None
        try:
            runtime = private_profile(env, profile_root)
            with logpath.open("w+b") as log:
                server, _display = start_xvfb(env, log)
                sys.stdout.write(env["DISPLAY"][1:] + "\n")
                sys.stdout.flush()
                server.wait()
        finally:
            stop(server)
            release(runtime)
        raise SystemExit(0)
    if mode == "bus":
        # Writes the unique private bus address into the given file, then waits.
        root = Path(sys.argv[2]) if len(sys.argv) > 2 else Path.cwd()
        runtime = None
        bus = None
        try:
            runtime = private_profile(env, root)
            bus, address = start_bus(env, root, runtime=runtime)
            target = Path(sys.argv[3]) if len(sys.argv) > 3 else root / "bus.address"
            target.write_text(address + "\n")
            bus.wait()
        finally:
            stop(bus)
            release(runtime)
        raise SystemExit(0)
    if mode == "supervise":
        # The resource owner for a shell harness: prepares the full private
        # environment (scrubbed session pointers, private HOME and all XDG
        # directories, short runtime, real private bus, optionally a private
        # Xvfb), writes a shell fragment the harness sources — unsets first,
        # then exports — and then just waits. Every exit path terminates the
        # owned children and removes the owned runtime dir; the harness only
        # ever kills this one exact supervisor pid.
        root = Path(sys.argv[2])
        envfile = Path(sys.argv[3])
        want_x11 = "--x11" in sys.argv[4:]
        root.mkdir(parents=True, exist_ok=True)
        runtime = None
        owned = []
        try:
            runtime = private_profile(env, root)
            bus, address = start_bus(env, root, runtime=runtime)
            owned.append(bus)
            display = None
            if want_x11:
                with (root / "xvfb.log").open("w+b") as log:
                    server, display = start_xvfb(env, log)
                owned.append(server)
            # Only session pointers are unset here: LD_PRELOAD/LD_LIBRARY_PATH
            # and the NPP_* test assets are the harness's own deliberate
            # configuration, set after this fragment is sourced.
            lines = ["unset " + " ".join(SHELL_SCRUB) + "\n"]
            for var in ("HOME", "XDG_CONFIG_HOME", "XDG_CACHE_HOME", "XDG_DATA_HOME",
                        "XDG_STATE_HOME", "XDG_RUNTIME_DIR", "DBUS_SESSION_BUS_ADDRESS"):
                lines.append("export " + var + "=" + _shell_quote(env[var]) + "\n")
            if display:
                lines.append("export DISPLAY=" + _shell_quote(display) + "\n")
            # Atomic publication: the harness polls for the file's existence,
            # so it must never observe a half-written fragment. The file is
            # unique per invocation (the shell prepass mints the path), and
            # this owner removes it in finally — a later or concurrent
            # invocation can never consume an obsolete readiness fragment.
            tmpfile = envfile.with_name(envfile.name + ".tmp")
            tmpfile.write_text("".join(lines))
            os.replace(tmpfile, envfile)
            # Wait until terminated; if an owned server dies on its own the
            # owner exits too — a silent half-dead session is worse than a
            # visible failure.
            while True:
                if os.getppid() == 1:
                    # The harness shell is gone (even SIGKILLed): the owner
                    # must not outlive it — finally still cleans everything.
                    raise SystemExit("harness shell gone, supervisor follows")
                for proc in owned:
                    if proc.poll() is not None:
                        raise SystemExit("owned private server exited unexpectedly")
                time.sleep(0.5)
        finally:
            stop_all(owned)
            release(runtime)
            try:
                envfile.unlink()
            except OSError:
                pass
        raise SystemExit(0)
    raise SystemExit("usage: private_desktop.py xvfb <logfile> | bus <root> <addrfile> | supervise <root> <envfile> [--x11]")


def _shell_quote(value):
    return "'" + str(value).replace("'", "'\\''") + "'"


if __name__ == "__main__":
    _cli()
