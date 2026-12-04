#!/usr/bin/env python3
"""Regression test for the private-desktop isolation contract itself.

Proves, with real servers and deliberately hostile input:
1. foreign session pointers in the inherited environment never reach the
   scrubbed child environment, and zero/empty/foreign display numbers are
   rejected;
2. a real private Xvfb yields a proven nonzero display that answers xprop,
   a private bus uses a unique socket, and kwin_x11 starts WITHOUT
   --replace (the exact invocation that once replaced the user's window
   manager is now impossible in every repo harness);
3. two harness lifecycles side by side never collide on displays, sockets
   or bus addresses;
4. teardown reaps everything — after an exception mid-scenario, and even
   after the harness is SIGKILLed (parent-death binding) no process
   carrying the run marker survives.
"""
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, str(Path(__file__).resolve().parent))
import private_desktop as pd

failures = []


def check(label, ok, detail=""):
    print(("PASS" if ok else "FAIL"), label, detail, flush=True)
    if not ok:
        failures.append(label)


def lifecycle(root, tag):
    """One full X11+bus lifecycle through the shared primitives, in a
    hostile inherited environment, with a deliberate exception in the
    middle — the finally teardown must still reap everything."""
    env = pd.scrubbed_env()
    runtime = pd.private_profile(env, root)
    kwin = None
    procs = []
    try:
        with (root / "xvfb.log").open("w+b") as log:
            try:
                display, number = pd.start_xvfb(env, log)
                procs.append(display)
                check(f"{tag}: nonzero private display", env["DISPLAY"] not in (":0", ":0.0"), env["DISPLAY"])
                out = subprocess.run(["xprop", "-root", "XENOCORE"], env=env,
                                     capture_output=True, text=True, timeout=8)
                check(f"{tag}: private server answers xprop", out.returncode == 0)
                bus, address = pd.start_bus(env, root)
                procs.append(bus)
                check(f"{tag}: bus address unique and private",
                      "npdbus-" in address and "/run/user/" not in address
                      and address.startswith("unix:path="), address[:60])
                if shutil.which("kwin_x11"):
                    # The invocation must never carry --replace: a private
                    # compositor instance must be additive, never hostile.
                    kwin = pd.spawn(["kwin_x11", "--no-kactivities"], env=env,
                                    stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
                    procs.append(kwin)
                    time.sleep(2.5)
                    check(f"{tag}: private kwin_x11 alive without --replace", kwin.poll() is None)
                raise RuntimeError("deliberate mid-scenario failure")
            finally:
                reaped, total = pd.stop_all(procs)
                shutil.rmtree(runtime, ignore_errors=True)
            check(f"{tag}: children reaped despite the exception", reaped == total, f"{reaped}/{total}")
    except RuntimeError as exc:
        if "deliberate" not in str(exc):
            raise
    remaining = pd.await_no_leftovers(env)
    check(f"{tag}: no leftover processes after teardown", not remaining, str(remaining[:4]))
    return env


def main():
    work = Path(__file__).resolve().parent.parent / "work"
    work.mkdir(exist_ok=True)
    scratch = Path(tempfile.mkdtemp(prefix="privdesk-", dir=work))

    # 1. Hostile input: the exact foreign pointers of the incident.
    hostile = dict(os.environ)
    hostile.update(DISPLAY=":0", XAUTHORITY="/run/user/1000/xauth",
                   WAYLAND_DISPLAY="wayland-0",
                   DBUS_SESSION_BUS_ADDRESS="unix:path=/run/user/1000/bus",
                   DBUS_STARTER_ADDRESS="unix:path=/run/user/1000/bus",
                   DBUS_STARTER_BUS_TYPE="session", SESSION_MANAGER="foreign",
                   QT_QPA_PLATFORM="xcb", QT_QPA_PLATFORMTHEME="kde")
    env = pd.scrubbed_env(hostile)
    gone = [v for v in ("DISPLAY", "WAYLAND_DISPLAY", "XAUTHORITY", "DBUS_SESSION_BUS_ADDRESS",
                        "DBUS_STARTER_ADDRESS", "DBUS_STARTER_BUS_TYPE", "SESSION_MANAGER",
                        "QT_QPA_PLATFORM", "QT_QPA_PLATFORMTHEME") if v in env]
    check("hostile session pointers never survive scrubbing", not gone, str(gone))
    check("zero display rejected", pd.valid_display_number(b"0\n") is None)
    check("empty display rejected", pd.valid_display_number(b"\n") is None)
    check("garbage display rejected", pd.valid_display_number(b"abc") is None)
    check("legitimate nonzero display accepted", pd.valid_display_number(b"7\n") == "7")
    check("run marker present and unique", bool(env.get(pd.MARKER)) and pd.scrubbed_env()[pd.MARKER] != env[pd.MARKER])

    # 2. One full lifecycle in the hostile environment.
    first = lifecycle(scratch / "one", "x11")

    # 3. Two simultaneous lifecycles in subprocesses: no collision possible.
    script = Path(__file__).resolve()
    parallel = []
    for tag in ("par-a", "par-b"):
        parallel.append(subprocess.Popen(
            [sys.executable, "-B", str(script), "--lifecycle", tag, str(scratch / tag)],
            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=dict(os.environ, **hostile)))
    outputs = []
    for proc in parallel:
        out, _ = proc.communicate(timeout=180)
        outputs.append((proc.returncode, out.decode(errors="replace")))
    for index, (code, out) in enumerate(outputs):
        check(f"parallel run {'ab'[index]} clean in hostile environment",
              code == 0 and "FAIL" not in out, out.strip().splitlines()[-1][:100] if out.strip() else "no output")
    disp = [line.split()[-1] for code, out in outputs for line in out.splitlines()
            if "nonzero private display" in line]
    check("parallel displays differ", len(set(disp)) == len(disp) and len(disp) == 2, str(disp))

    # 4. SIGKILLed harness: the parent-death binding must collect the children.
    victim_env = pd.scrubbed_env()
    pd.private_profile(victim_env, scratch / "victim")
    victim = subprocess.Popen([sys.executable, "-B", str(script), "--crashme"],
                              env=dict(os.environ, **{pd.MARKER: victim_env[pd.MARKER]}),
                              stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    line = victim.stdout.readline().decode()  # child reports "ready" with xvfb up
    check("crash victim started its server", line.strip() == "ready", line.strip()[:60])
    victim.kill()
    victim.wait(5)
    remaining = pd.await_no_leftovers(victim_env, seconds=6)
    check("SIGKILLed harness leaves no live test processes", not remaining, str(remaining[:4]))

    # 5. Wayland socket uniqueness is structural.
    first_sock, second_sock = pd.unique_socket_name("wl"), pd.unique_socket_name("wl")
    check("wayland socket names unique per run", first_sock != second_sock)

    # 6. Hostile synthetic session as input to a REAL entry point: decoy
    # HOME with canary KDE configs, decoy XDG dirs, DISPLAY=:0, foreign bus
    # and starter variables — the exact shape of the incident environment.
    # startup.py is the fastest real harness: it must ignore every decoy,
    # run its own server, and leave both the decoys and the process table
    # exactly as they were.
    decoy = scratch / "decoy"
    canaries = {}
    for rel in ("home/.config/kwinrc", "home/.config/kwinoutputconfig.json",
                "home/.config/kglobalshortcutsrc", "home/.cache/seed",
                "config/plasma-org.kde.plasma.desktop-appletsrc"):
        target = decoy / rel
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(("canary " + rel + "\n").encode() * 4)
        canaries[rel] = hashlib.sha256(target.read_bytes()).hexdigest()
    decoy_runtime = decoy / "runtime"
    decoy_runtime.mkdir(parents=True)
    (decoy_runtime / "bus").write_bytes(b"not a socket")
    hostile_input = dict(os.environ)
    hostile_input.update(
        HOME=str(decoy / "home"),
        XDG_CONFIG_HOME=str(decoy / "config"), XDG_CACHE_HOME=str(decoy / "home/.cache"),
        XDG_DATA_HOME=str(decoy / "data"), XDG_STATE_HOME=str(decoy / "state"),
        XDG_RUNTIME_DIR=str(decoy_runtime),
        DISPLAY=":0", XAUTHORITY=str(decoy / "xauth"), WAYLAND_DISPLAY="wayland-0",
        DBUS_SESSION_BUS_ADDRESS="unix:path=" + str(decoy_runtime / "bus"),
        DBUS_STARTER_ADDRESS="unix:path=" + str(decoy_runtime / "bus"),
        DBUS_STARTER_BUS_TYPE="session", SESSION_MANAGER="foreign/ice",
        QT_QPA_PLATFORM="xcb", QT_QPA_PLATFORMTHEME="kde")
    entry = Path(__file__).resolve().parent / "startup.py"
    control = subprocess.Popen([sys.executable, "-B", str(entry)],
                               stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                               env=hostile_input)
    try:
        out, _ = control.communicate(timeout=420)
    except subprocess.TimeoutExpired:
        control.kill()
        out, _ = control.communicate()
    text = out.decode(errors="replace")
    check("real entry point passes under a hostile session environment",
          control.returncode == 0 and "PASS" in text,
          (text.strip().splitlines() or ["no output"])[-1][:110])
    broken = [rel for rel, digest in canaries.items()
              if not (decoy / rel).exists() or hashlib.sha256((decoy / rel).read_bytes()).hexdigest() != digest]
    check("decoy home profile and configs byte-identical afterwards", not broken, str(broken))
    grown = [p for p in decoy.rglob("*") if p.is_file() and str(p.relative_to(decoy)) not in canaries
             and p.name != "bus"]
    check("no writes anywhere inside the decoy profile", not grown, str(grown[:3]))
    check("decoy bus placeholder untouched", (decoy_runtime / "bus").read_bytes() == b"not a socket")
    stray = []
    for entry_proc in Path("/proc").iterdir():
        if not entry_proc.name.isdecimal():
            continue
        try:
            if entry_proc.stat().st_uid == os.getuid() and b"NPP_PRIVATE_DESKTOP_RUN" in (entry_proc / "environ").read_bytes():
                stray.append(int(entry_proc.name))
        except (FileNotFoundError, PermissionError, ProcessLookupError):
            pass
    check("no marked test processes survive the real entry point", not stray, str(stray[:4]))

    shutil.rmtree(scratch, ignore_errors=True)
    if failures:
        print("FAIL private-desktop-check:", failures, flush=True)
        return 1
    print("PASS private-desktop-check: isolation contract holds", flush=True)
    return 0


def lifecycle_subprocess():
    tag, root = sys.argv[2], Path(sys.argv[3])
    root.mkdir(parents=True, exist_ok=True)
    env = lifecycle(root, tag)
    return 0 if not failures else 1


def crashme():
    # Start a real server through the hardened primitive, report readiness,
    # then never clean up — the parent is about to be SIGKILLed.
    env = pd.scrubbed_env()
    root = Path(tempfile.mkdtemp(prefix="crashme-", dir=Path(__file__).resolve().parent.parent / "work"))
    pd.private_profile(env, root)
    log = open(root / "x.log", "w+b")
    display, _ = pd.start_xvfb(env, log)
    bus, _ = pd.start_bus(env, root)
    print("ready", flush=True)
    time.sleep(120)


if __name__ == "__main__":
    if len(sys.argv) > 1 and sys.argv[1] == "--lifecycle":
        sys.exit(lifecycle_subprocess())
    if len(sys.argv) > 1 and sys.argv[1] == "--crashme":
        crashme()
        sys.exit(0)
    sys.exit(main())
