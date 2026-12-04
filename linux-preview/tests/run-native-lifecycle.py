"""Lifecycle regression for the two native-picker seat tests — the abnormal
exit paths only. The NORMAL full-path teardown is already proven by the seat
tests themselves (both end with an exact marker-leftover verification), so
this harness never re-runs the expensive behavioral scenarios; it covers
what they cannot observe themselves:

  * SIGTERM to the test's own python process at the fragile startup point —
    the moment its private Xvfb is observed up, before/around the compositor
    spawn. The test must unwind through its finally, reap exactly its own
    children in reverse order, release its runtime, and exit 143;
  * a startup error with resources held: a failing compiler shim hits the
    early build stage on X11 (bus and runtime held) and the clip-sender
    build on Wayland, where the whole compositor stack is already up.

Every child runs with a controlled environment: HOME and the XDG dirs point
at this harness's canary tree (any write there is detected byte-exact), the
session pointers are scrubbed, and a unique per-case token
(NPP_LIFECYCLE_TOKEN) is injected — child descendants inherit it through the
isolation contract, so scanning never attributes a parallel run's processes
to this case. Only the harness's own saved Popen handles are ever signalled.
The neighbouring private session is prepared and released through the same
private_desktop machinery as the tests themselves; on SIGTERM of THIS
harness its finally reaps the current child entry first, then the neighbour,
then its own runtime — on the normal, the error and the interrupted path
alike.
"""

import hashlib
import os
from pathlib import Path
import shutil
import signal
import subprocess
import sys
import tempfile
import time
import uuid

import private_desktop

preview = Path(__file__).resolve().parents[1]
work = preview / "work"

ENTRIES = {
    "x11": preview / "tests" / "run-native-kde.py",
    "wayland": preview / "tests" / "run-native-kde-wayland.py",
}

TOKEN = "NPP_LIFECYCLE_TOKEN"
GUI_COMMS = {"Xvfb", "kwin_x11", "kwin_wayland"}
SESSION_POINTERS = ("DISPLAY", "WAYLAND_DISPLAY", "WAYLAND_SOCKET", "XAUTHORITY",
                    "DBUS_SESSION_BUS_ADDRESS", "DBUS_STARTER_ADDRESS", "DBUS_STARTER_BUS_TYPE",
                    "SESSION_MANAGER", "AT_SPI_BUS_ADDRESS")


def term_exit(signum, _frame):
    raise SystemExit(128 + signum)


def token_processes(token):
    """(pid, comm) pairs carrying exactly this case's token — read-only."""
    found = []
    needle = (TOKEN + "=" + token).encode()
    for entry in Path("/proc").iterdir():
        if not entry.name.isdecimal():
            continue
        try:
            if entry.stat().st_uid != os.getuid():
                continue
            if needle in (entry / "environ").read_bytes().split(b"\0"):
                found.append((int(entry.name), (entry / "comm").read_text().strip()))
        except (FileNotFoundError, PermissionError, ProcessLookupError):
            pass
    return found


def runtime_dirs():
    return sorted(p.name for p in Path("/tmp").iterdir()
                  if p.name.startswith(("npprt-", "npdbus-")) and p.is_dir())


def reap_child(proc, grace=25):
    """Terminate, then honestly wait for the child's own finally — the seat
    tests serialise several process stops and a bus teardown, which takes
    seconds. SIGKILL only when the grace expires, and only ever through the
    saved handle."""
    if proc.poll() is not None:
        return
    proc.terminate()
    try:
        proc.wait(grace)
    except subprocess.TimeoutExpired:
        proc.kill()
        proc.wait(5)


def main():
    signal.signal(signal.SIGTERM, term_exit)
    signal.signal(signal.SIGINT, term_exit)

    # Signals stay pending until the teardown machinery exists: a SIGTERM
    # landing inside prepare() must not leak the neighbour bus it starts.
    signal.pthread_sigmask(signal.SIG_BLOCK, {signal.SIGTERM, signal.SIGINT})
    root = Path(tempfile.mkdtemp(prefix="run-lifecycle-", dir=work))
    neigh_root = root / "neighbour"
    neigh_root.mkdir()
    neigh_env, neigh_runtime, neigh_bus = private_desktop.prepare(neigh_root)
    current = None  # the harness's own saved handle of the running child entry
    failures = []

    def check(name, ok, detail=""):
        if ok:
            print("PASS", name, flush=True)
        else:
            failures.append(name)
            print("FAIL", name, detail[:300], flush=True)

    def neighbour_alive():
        if neigh_bus.poll() is not None:
            return False
        try:
            out = subprocess.run(["dbus-send", "--session", "--print-reply",
                                  "--dest=org.freedesktop.DBus", "/org/freedesktop/DBus",
                                  "org.freedesktop.DBus.ListActivatableNames"],
                                 env=dict(neigh_env), capture_output=True, text=True, timeout=4)
            return out.returncode == 0 and "org.freedesktop.DBus" in out.stdout
        except (OSError, subprocess.SubprocessError):
            return False

    def run_cases():
        nonlocal current

        # Canary tree: the controlled HOME/XDG every child entry inherits.
        # Any write by a child or its descendants is detected byte-exact.
        canary_home = root / "canary-home"
        canaries = {}
        for rel in (".config/kwinrc", ".config/kglobalshortcutsrc", ".local/share/keep.txt"):
            target = canary_home / rel
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(("canary " + rel + "\n").encode() * 8)
            canaries[rel] = hashlib.sha256(target.read_bytes()).hexdigest()

        def canary_state():
            state = {}
            for path in sorted(canary_home.rglob("*")):
                if path.is_file():
                    state[str(path.relative_to(canary_home))] = hashlib.sha256(path.read_bytes()).hexdigest()
            return state

        (canary_home / ".cache").mkdir(exist_ok=True)
        (canary_home / ".local" / "state").mkdir(parents=True, exist_ok=True)
        canary_baseline = canary_state()
        for rel, digest in canaries.items():
            if canary_baseline.get(rel) != digest:
                raise RuntimeError("canary setup inconsistent")

        # Shim: compilers that always fail — a forced startup error. On X11 it
        # hits the early build stage (bus+runtime held), on Wayland the
        # clip-sender build after the whole compositor stack is already up;
        # the exact Xvfb/compositor registration window is covered
        # deterministically by the SIGTERM case, which fires the moment the X
        # server appears — before the compositor spawn, without any tuned delay.
        shim_cc = root / "shim-cc"
        shim_cc.mkdir()
        for compiler in ("c++", "g++"):
            script = shim_cc / compiler
            script.write_text("#!/bin/sh\necho 'shim compiler: forced startup failure' >&2\nexit 1\n")
            script.chmod(0o755)

        def controlled_env(token, shim_dir=None):
            env = dict(os.environ)
            for var in SESSION_POINTERS:
                env.pop(var, None)
            env.update(HOME=str(canary_home),
                       XDG_CONFIG_HOME=str(canary_home / ".config"),
                       XDG_CACHE_HOME=str(canary_home / ".cache"),
                       XDG_DATA_HOME=str(canary_home / ".local" / "share"),
                       XDG_STATE_HOME=str(canary_home / ".local" / "state"))
            env[TOKEN] = token
            if shim_dir is not None:
                env["PATH"] = str(shim_dir) + ":" + env.get("PATH", "/usr/bin:/bin")
            return env

        def settle_and_verify(case, token, base_dirs):
            deadline = time.monotonic() + 15
            while time.monotonic() < deadline:
                if not token_processes(token) and sorted(set(runtime_dirs()) - set(base_dirs)) == []:
                    break
                time.sleep(.15)
            survivors = token_processes(token)
            extra_dirs = sorted(set(runtime_dirs()) - set(base_dirs))
            check(case + ": no surviving child processes", not survivors, str(survivors[:4]))
            check(case + ": no surviving runtime dirs", not extra_dirs, str(extra_dirs[:4]))
            check(case + ": neighbour session survived", neighbour_alive(), "")
            check(case + ": canary HOME/XDG untouched", canary_state() == canary_baseline,
                  str(sorted(set(canary_state()) ^ set(canary_baseline))[:4]))

        def run_entry(tag, mode):
            nonlocal current
            token = uuid.uuid4().hex
            shim = shim_cc if mode == "startup-error" else None
            env = controlled_env(token, shim)
            # The child handle is registered inside a deferred-signal window:
            # a SIGTERM landing between Popen and the assignment must still
            # find the child owned by this harness's finally.
            with private_desktop.deferred_signals():
                proc = private_desktop.spawn([sys.executable, "-B", str(ENTRIES[tag])],
                                             env=env, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
                current = proc
            try:
                if mode == "sigterm":
                    # Fire the moment this case's own X server is observed up —
                    # the exact fragile window between start_xvfb and the
                    # compositor spawn. No settling delay: the cleanup contract
                    # must hold at ANY point, not at a tuned one.
                    deadline = time.monotonic() + 240
                    while time.monotonic() < deadline:
                        if any(comm in GUI_COMMS for _pid, comm in token_processes(token)):
                            break
                        if proc.poll() is not None:
                            break
                        time.sleep(.1)
                    if proc.poll() is None:
                        proc.send_signal(signal.SIGTERM)
                out, err = proc.communicate(timeout=600)
            finally:
                reap_child(proc)
                current = None
            return proc.returncode, out.decode(errors="replace"), err.decode(errors="replace"), token

        time.sleep(.3)
        check("neighbouring private bus answers before the cases", neighbour_alive(), "")
        base_dirs = runtime_dirs()

        for tag in ("x11", "wayland"):
            code, out, err, token = run_entry(tag, "sigterm")
            check(tag + " sigterm: exit 143 through the finally handler", code == 143,
                  "exit=%s stderr=%s" % (code, err[-160:]))
            check(tag + " sigterm: no teardown failure report", "survived teardown" not in err,
                  err[-160:])
            settle_and_verify(tag + " sigterm", token, base_dirs)

            code, out, err, token = run_entry(tag, "startup-error")
            check(tag + " startup-error: nonzero exit", code != 0, "exit=0")
            settle_and_verify(tag + " startup-error", token, base_dirs)

    try:
        signal.pthread_sigmask(signal.SIG_UNBLOCK, {signal.SIGTERM, signal.SIGINT})
        run_cases()
    finally:
        # The current child entry first — terminated, with the grace its own
        # finally needs — then the neighbour bus, then the owned runtime, on
        # the normal, the error and the interrupted path alike.
        if current is not None:
            reap_child(current)
        private_desktop.stop(neigh_bus)
        private_desktop.release(neigh_runtime)
        shutil.rmtree(root, ignore_errors=True)

    if failures:
        print("run native lifecycle:", len(failures), "FAILURES", flush=True)
        raise SystemExit(1)
    print("PASS run native picker test lifecycle: SIGTERM at the Xvfb/compositor window and startup "
          "errors release exactly the test's own resources, exit 143, neighbour survives", flush=True)


if __name__ == "__main__":
    main()
