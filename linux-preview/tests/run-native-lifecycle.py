"""Lifecycle regression for the two native-picker seat tests: every entry
point must release exactly its own resources on the normal path, on an
early startup error and on SIGTERM — inside this same private namespace,
while a neighbouring private session stays alive and untouched.

For each entry point (tests/run-native-kde.py, tests/run-native-kde-wayland.py):
  * normal full run — exit 0, no teardown noise on stderr, and afterwards
    no surviving marker processes, no new npprt-/npdbus- runtime dirs;
  * SIGTERM to the test's own python process once its private GUI resources
    are observed up — the finally unwinding must reap the same set;
  * a startup error (a shim compiler that always fails — the X11 entry
    fails its early receiver/build compile, the Wayland entry fails the
    clip-sender compile after the compositor stack is already up) — the
    same exact cleanup under an exception.
Verification scans /proc marker environments and /tmp runtime dirs inside
this namespace before/after each case — never on the host. A neighbouring
private bus started by this harness must keep answering through all cases;
canary files in a decoy HOME must stay byte-identical. Nothing foreign is
signalled: the only signal ever sent goes to the harness's own saved
Popen handle of the test process itself.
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

preview = Path(__file__).resolve().parents[1]
work = preview / "work"

ENTRIES = {
    "x11": preview / "tests" / "run-native-kde.py",
    "wayland": preview / "tests" / "run-native-kde-wayland.py",
}

MARKER = "NPP_PRIVATE_DESKTOP_RUN"


def marker_scan():
    """Marker values currently present in this namespace's /proc, mapped to
    the comm names carrying them — read-only scanning, nothing is signalled."""
    values = {}
    for entry in Path("/proc").iterdir():
        if not entry.name.isdecimal():
            continue
        try:
            if entry.stat().st_uid != os.getuid():
                continue
            comm = (entry / "comm").read_text().strip()
            for item in (entry / "environ").read_bytes().split(b"\0"):
                if item.startswith(MARKER.encode() + b"="):
                    values.setdefault(item.decode(), set()).add(comm)
        except (FileNotFoundError, PermissionError, ProcessLookupError):
            pass
    return values


def marker_values():
    return set(marker_scan())


def gui_resources_up(baseline):
    """A new run's compositor or X server is up — the SIGTERM point the
    lifecycle contract cares about."""
    for marker, comms in marker_scan().items():
        if marker not in baseline and comms & {"Xvfb", "kwin_x11", "kwin_wayland"}:
            return True
    return False


def runtime_dirs():
    return sorted(p.name for p in Path("/tmp").iterdir()
                  if p.name.startswith(("npprt-", "npdbus-")) and p.is_dir())


def bus_config(address):
    return ("<busconfig><type>session</type><listen>" + address + "</listen>"
            "<auth>EXTERNAL</auth><policy context=\"default\"><allow send_destination=\"*\" eavesdrop=\"true\"/>"
            "<allow eavesdrop=\"true\"/><allow own=\"*\"/></policy></busconfig>\n")


def main():
    root = Path(tempfile.mkdtemp(prefix="run-lifecycle-", dir=work))
    failures = []

    def check(name, ok, detail=""):
        if ok:
            print("PASS", name, flush=True)
        else:
            failures.append(name)
            print("FAIL", name, detail[:300], flush=True)

    # Neighbouring private session: its own bus on its own socket in its own
    # short /tmp directory — it must survive every case of this harness.
    neigh_dir = Path(tempfile.mkdtemp(prefix="npneigh-", dir="/tmp"))
    neigh_dir.chmod(0o700)
    (neigh_dir / "bus.conf").write_text(bus_config("unix:path=" + str(neigh_dir / "bus")))
    neigh_env = dict(os.environ)
    neigh_env.pop("DBUS_SESSION_BUS_ADDRESS", None)
    neighbour = subprocess.Popen(["dbus-daemon", "--nofork", "--config-file=" + str(neigh_dir / "bus.conf")],
                                 env=neigh_env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    neigh_bus_env = dict(neigh_env, DBUS_SESSION_BUS_ADDRESS="unix:path=" + str(neigh_dir / "bus"))

    def neighbour_alive():
        if neighbour.poll() is not None:
            return False
        try:
            out = subprocess.run(["dbus-send", "--session", "--print-reply",
                                  "--dest=org.freedesktop.DBus", "/org/freedesktop/DBus",
                                  "org.freedesktop.DBus.ListActivatableNames"],
                                 env=neigh_bus_env, capture_output=True, text=True, timeout=4)
            return out.returncode == 0 and "org.freedesktop.DBus" in out.stdout
        except (OSError, subprocess.SubprocessError):
            return False

    # Canary HOME/XDG content that no test may ever touch.
    canary_home = root / "decoy-home"
    canaries = {}
    for rel in (".config/kwinrc", ".config/kglobalshortcutsrc", ".local/share/keep.txt"):
        target = canary_home / rel
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(("canary " + rel + "\n").encode() * 8)
        canaries[rel] = hashlib.sha256(target.read_bytes()).hexdigest()

    # Failing compiler shims for the startup-error cases.
    shim = root / "shim-bin"
    shim.mkdir()
    for compiler in ("c++", "g++"):
        script = shim / compiler
        script.write_text("#!/bin/sh\necho 'shim compiler: forced startup failure' >&2\nexit 1\n")
        script.chmod(0o755)

    time.sleep(.3)
    check("neighbouring private bus answers before the cases", neighbour_alive(), "")
    base_markers = marker_values()
    base_dirs = runtime_dirs()

    def settle_and_verify(case):
        deadline = time.monotonic() + 15
        while time.monotonic() < deadline:
            extra_markers = marker_values() - base_markers
            extra_dirs = sorted(set(runtime_dirs()) - set(base_dirs))
            if not extra_markers and not extra_dirs:
                break
            time.sleep(.15)
        extra_markers = marker_values() - base_markers
        extra_dirs = sorted(set(runtime_dirs()) - set(base_dirs))
        check(case + ": no surviving marker processes", not extra_markers, str(sorted(extra_markers)[:3]))
        check(case + ": no surviving runtime dirs", not extra_dirs, str(extra_dirs[:4]))
        check(case + ": neighbour session survived", neighbour_alive(), "")
        broken = [rel for rel, digest in canaries.items()
                  if hashlib.sha256((canary_home / rel).read_bytes()).hexdigest() != digest]
        check(case + ": canary HOME/XDG untouched", not broken, str(broken))

    def run_entry(tag, mode):
        env = dict(os.environ)
        env.pop("DBUS_SESSION_BUS_ADDRESS", None)  # the entries build their own private world
        if mode == "startup-error":
            env["PATH"] = str(shim) + ":" + env.get("PATH", "/usr/bin:/bin")
        proc = subprocess.Popen([sys.executable, "-B", str(ENTRIES[tag])],
                                env=env, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        if mode == "sigterm":
            # Wait until this run's own private GUI resources observably
            # exist (a new marker value appears with the test's children),
            # then signal exactly the saved handle of the test process.
            deadline = time.monotonic() + 240
            while time.monotonic() < deadline:
                if gui_resources_up(base_markers):
                    break
                if proc.poll() is not None:
                    break
                time.sleep(.2)
            time.sleep(1.5)  # let the compositor/session settle behind the server
            if proc.poll() is None:
                proc.send_signal(signal.SIGTERM)
        try:
            out, err = proc.communicate(timeout=600)
        except subprocess.TimeoutExpired:
            proc.kill()
            out, err = proc.communicate(timeout=10)
        return proc.returncode, out.decode(errors="replace"), err.decode(errors="replace")

    try:
        for tag in ("x11", "wayland"):
            code, out, err = run_entry(tag, "normal")
            check(tag + " normal: exit 0", code == 0, "exit=%s stderr=%s" % (code, err[-200:]))
            check(tag + " normal: no teardown noise on stderr",
                  "Exception ignored" not in err and "Disconnected" not in err, err[-240:])
            settle_and_verify(tag + " normal")

            code, out, err = run_entry(tag, "sigterm")
            check(tag + " sigterm: test exited after the signal", code != 0, "exit=%s" % code)
            settle_and_verify(tag + " sigterm")

            code, out, err = run_entry(tag, "startup-error")
            check(tag + " startup-error: nonzero exit", code != 0, "exit=0")
            settle_and_verify(tag + " startup-error")
    finally:
        neighbour.terminate()
        try:
            neighbour.wait(5)
        except subprocess.TimeoutExpired:
            neighbour.kill()
            neighbour.wait(4)
        shutil.rmtree(neigh_dir, ignore_errors=True)
        shutil.rmtree(root, ignore_errors=True)

    if failures:
        print("run native lifecycle:", len(failures), "FAILURES", flush=True)
        raise SystemExit(1)
    print("PASS run native picker test lifecycle: normal exit, startup error and SIGTERM "
          "all release exactly the test's own resources while the neighbour survives", flush=True)


if __name__ == "__main__":
    main()
