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
import uuid

sys.path.insert(0, str(Path(__file__).resolve().parent))
import private_desktop as pd

failures = []


# Exact-ownership scan token: injected into the environment of the entry
# point under test, inherited by every descendant (nothing in the isolation
# contract unsets it — it is not a session pointer), and never present in
# foreign processes such as the parent suite's own legitimate bus. Scanning
# for the exact VAR=value environ entry is what makes "did MY run leak" a
# different question from "does ANY marked process exist".
TOKEN_VAR = "NPP_DESKTOP_CHECK_TOKEN"


def scan_token(token):
    """Pids of running processes carrying the exact token environ entry —
    the proof of ownership for the run the token was injected into."""
    needle = (TOKEN_VAR + "=" + token).encode()
    found = []
    for entry_proc in Path("/proc").iterdir():
        if not entry_proc.name.isdecimal():
            continue
        try:
            if entry_proc.stat().st_uid == os.getuid() and needle in (entry_proc / "environ").read_bytes().split(b"\0"):
                found.append(int(entry_proc.name))
        except (FileNotFoundError, PermissionError, ProcessLookupError):
            pass
    return found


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
                bus, address = pd.start_bus(env, root, runtime=runtime)
                procs.append(bus)
                check(f"{tag}: bus address unique and private",
                      "/npprt-" in address and "/run/user/" not in address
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
    # The boundary hands this run a private /tmp namespace: every npprt-/
    # npdbus- entry visible here belongs to this test, so the exact count
    # before and after is a meaningful leak proof of the check itself.
    artifact_count_before = len([p for p in Path("/tmp").iterdir()
                                 if p.name.startswith(("npprt-", "npdbus-", "npdecoyrt-"))])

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

    # 4. SIGKILLed harness: the parent-death binding must collect the
    # children. The victim runs inside this scratch, and the parent verifies
    # exactly what the victim reports — the real marker, the real runtime
    # and the real child pids — never assumptions of its own.
    victim_runtime = None
    victim = subprocess.Popen([sys.executable, "-B", str(script), "--crashme", str(scratch / "victim")],
                              stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    try:
        report = {}
        for _ in range(4):
            line = victim.stdout.readline().decode().strip()
            key, _, value = line.partition(" ")
            report[key] = value if value else key
        victim_runtime = Path(report["runtime"]) if "runtime" in report else None
        victim_marker = report.get("marker", "")
        victim_children = [int(pid) for pid in report.get("children", "").split()]
        check("crash victim started its server", report.get("ready") == "ready",
              str(report.get("ready"))[:40])
        check("crash victim reported real child pids", len(victim_children) == 2,
              str(victim_children))
        alive_before = [pid for pid in victim_children if Path("/proc", str(pid)).exists()]
        check("at least one victim child visible before SIGKILL", bool(alive_before),
              f"{len(alive_before)}/{len(victim_children)}")
        victim.kill()
        victim.wait(5)
        # pdeathsig delivers SIGTERM to the exact children once the victim is
        # gone; wait bounded for precisely those pids to disappear.
        deadline = time.monotonic() + 6
        surviving = [pid for pid in victim_children if Path("/proc", str(pid)).exists()]
        while surviving and time.monotonic() < deadline:
            time.sleep(0.1)
            surviving = [pid for pid in victim_children if Path("/proc", str(pid)).exists()]
        check("SIGKILLed harness: exact victim children are gone", not surviving, str(surviving))
        remaining = pd.await_no_leftovers({pd.MARKER: victim_marker}, seconds=3)
        check("SIGKILLed harness leaves no live test processes", not remaining, str(remaining[:4]))
    finally:
        if victim.poll() is None:
            victim.kill()
            victim.wait(5)
        # The victim itself can never clean up after a SIGKILL; the exact
        # runtime path it reported is removed here — never a pattern.
        if victim_runtime is not None:
            pd.release(victim_runtime)
    check("crash victim runtime dir removed by exact path",
          victim_runtime is not None and not victim_runtime.exists())

    # 5. Wayland socket uniqueness is structural.
    first_sock, second_sock = pd.unique_socket_name("wl"), pd.unique_socket_name("wl")
    check("wayland socket names unique per run", first_sock != second_sock)

    # 5b. Bus startup failure on a decoy binary in a private directory:
    # prepare() must release the owned runtime on the partial startup too.
    decoy_bin = scratch / "decoy-bin"
    decoy_bin.mkdir()
    fake = decoy_bin / "dbus-daemon"
    fake.write_text("#!/bin/sh\nexit 1\n")
    fake.chmod(0o755)
    fail_env = pd.scrubbed_env()
    fail_env["PATH"] = str(decoy_bin) + ":" + fail_env.get("PATH", os.defpath)
    npprt_before = sorted(p.name for p in Path("/tmp").iterdir() if p.name.startswith("npprt-"))
    failed = False
    try:
        pd.prepare(scratch / "failcase", base=fail_env)
    except Exception:
        failed = True
    check("decoy dbus-daemon fails the startup loudly", failed)
    npprt_after = sorted(p.name for p in Path("/tmp").iterdir() if p.name.startswith("npprt-"))
    check("failed bus startup releases the owned runtime", npprt_after == npprt_before,
          f"before={len(npprt_before)} after={len(npprt_after)}")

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
    run_token = uuid.uuid4().hex
    hostile_input[TOKEN_VAR] = run_token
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
    stray = scan_token(run_token)
    check("no marked test processes survive the real entry point", not stray, str(stray[:4]))

    # The scan must distinguish THIS run's leak from a foreign process: the
    # full suite itself keeps its own legitimate supervisor and bus alive
    # while this check runs, and they carry the generic marker — a plain
    # substring scan false-positives on exactly that parent/neighbour. Prove
    # the discrimination with a live neighbouring control: a real foreign
    # supervised bus (generic marker, no token) must be invisible to the
    # scan, while a process carrying this run's token must be caught.
    foreign_root = scratch / "foreign-control"
    foreign_root.mkdir()
    foreign = subprocess.Popen([sys.executable, "-B", str(Path(__file__).resolve().parent / "private_desktop.py"),
                                "supervise", str(foreign_root), str(foreign_root / "iso.env")],
                               stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    foreign_leak = subprocess.Popen(["sleep", "30"], env=dict(os.environ, **{TOKEN_VAR: run_token}))
    try:
        for _ in range(100):
            if (foreign_root / "iso.env").exists() or foreign.poll() is not None:
                break
            time.sleep(0.05)
        check("neighbouring foreign bus came up for the discrimination control",
              (foreign_root / "iso.env").exists() and foreign.poll() is None, "")
        visible = scan_token(run_token)
        check("scan catches this run's own leak exactly", foreign_leak.pid in visible, str(visible[:4]))
        foreign_pids = {foreign.pid}
        try:
            foreign_pids.update(int(p) for p in subprocess.run(["ps", "-o", "pid=", "--ppid", str(foreign.pid)],
                                                               capture_output=True, text=True).stdout.split())
        except (ValueError, OSError):
            pass
        check("scan ignores the foreign bus and its supervisor", not (foreign_pids & set(visible)),
              str(sorted(foreign_pids & set(visible))[:4]))
    finally:
        foreign_leak.terminate()
        foreign_leak.wait(5)
        foreign.terminate()
        foreign.wait(5)

    # 7. Shell entry points: the same hostile synthetic session, now with
    # real LISTENING decoy sockets (any accidental connection would be
    # observable), fed to a representative shell harness. One normal run
    # must pass with zero contact with the decoys; one aborted run (SIGTERM
    # mid-compile) must still collect the supervisor, its children and the
    # owned runtime/socket directories. A neighbouring lifecycle keeps
    # running through both — it must be unaffected.
    import socket as sockmod
    import threading

    shell_decoy = scratch / "shell-decoy"
    shell_canaries = {}
    for rel in ("home/.config/kwinrc", "home/.config/kglobalshortcutsrc", "home/.config/kwinoutputconfig.json"):
        target = shell_decoy / rel
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(("shell canary " + rel + "\n").encode() * 4)
        shell_canaries[rel] = hashlib.sha256(target.read_bytes()).hexdigest()
    # The listening decoy sockets must fit the unix path limit: like any real
    # runtime dir, the decoy runtime lives in short ASCII /tmp, not in the
    # (possibly Cyrillic) project tree. Owned exactly, removed in cleanup.
    shell_runtime = Path(tempfile.mkdtemp(prefix="npdecoyrt-", dir="/tmp"))
    listeners = []
    contacts = []
    for name in ("bus", "wayland-0"):
        listener = sockmod.socket(sockmod.AF_UNIX, sockmod.SOCK_STREAM)
        listener.bind(str(shell_runtime / name))
        listener.listen(4)
        listeners.append(listener)
    listening = threading.Event()
    listening.set()

    def watch():
        while listening.is_set():
            for listener in listeners:
                listener.settimeout(0.2)
                try:
                    conn, _ = listener.accept()
                    contacts.append("contact")
                    conn.close()
                except sockmod.timeout:
                    pass
                except OSError:
                    return

    watcher = threading.Thread(target=watch, daemon=True)
    watcher.start()
    shell_hostile = dict(os.environ)
    shell_hostile.update(
        HOME=str(shell_decoy / "home"),
        XDG_CONFIG_HOME=str(shell_decoy / "home/.config"), XDG_CACHE_HOME=str(shell_decoy / "home/.cache"),
        XDG_DATA_HOME=str(shell_decoy / "data"), XDG_STATE_HOME=str(shell_decoy / "state"),
        XDG_RUNTIME_DIR=str(shell_runtime),
        DISPLAY=":0", XAUTHORITY=str(shell_decoy / "xauth"), WAYLAND_DISPLAY="wayland-0",
        DBUS_SESSION_BUS_ADDRESS="unix:path=" + str(shell_runtime / "bus"),
        DBUS_STARTER_ADDRESS="unix:path=" + str(shell_runtime / "bus"),
        DBUS_STARTER_BUS_TYPE="session", SESSION_MANAGER="foreign/ice",
        QT_QPA_PLATFORM="xcb", QT_QPA_PLATFORMTHEME="kde")
    shell_token = uuid.uuid4().hex
    shell_hostile[TOKEN_VAR] = shell_token
    shell_entry = Path(__file__).resolve().parent / "editor-status.sh"
    neighbour = subprocess.Popen([sys.executable, "-B", str(script), "--lifecycle", "neighbour", str(scratch / "neighbour")],
                                 stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=dict(os.environ, **hostile))
    normal = subprocess.Popen(["bash", str(shell_entry)], stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                              env=shell_hostile)
    try:
        out, _ = normal.communicate(timeout=420)
    except subprocess.TimeoutExpired:
        normal.kill()
        out, _ = normal.communicate()
    shell_text = out.decode(errors="replace")
    check("shell entry passes under the hostile session environment",
          normal.returncode == 0, (shell_text.strip().splitlines() or ["no output"])[-1][:110])
    broken = [rel for rel, digest in shell_canaries.items()
              if not (shell_decoy / rel).exists()
              or hashlib.sha256((shell_decoy / rel).read_bytes()).hexdigest() != digest]
    check("shell run: decoy configs byte-identical", not broken, str(broken))
    grown = [p for p in shell_decoy.rglob("*") if p.is_file()
             and str(p.relative_to(shell_decoy)) not in shell_canaries]
    check("shell run: zero writes inside the decoy profile", not grown, str(grown[:3]))
    check("shell run: zero connections to the listening decoy sockets", not contacts, str(len(contacts)))

    # Abort path: SIGTERM the harness mid-compile; owner teardown must be
    # complete by the time the shell is gone.
    aborted = subprocess.Popen(["bash", str(shell_entry)], stdout=subprocess.DEVNULL,
                               stderr=subprocess.DEVNULL, env=shell_hostile)
    time.sleep(4)
    before = {p.name for p in Path("/tmp").iterdir() if p.name.startswith("npprt-")}
    aborted.terminate()
    try:
        aborted.wait(20)
    except subprocess.TimeoutExpired:
        aborted.kill()
        aborted.wait(5)
    time.sleep(2)  # bounded settle for the orphaned-then-following supervisor
    leftover_runs = sorted(p.name for p in Path("/tmp").iterdir()
                           if p.name.startswith(("npprt-", "npdbus-")) and p.name not in before)
    check("aborted shell run: owned runtime/socket dirs removed", not leftover_runs, str(leftover_runs[:3]))
    stray_shell = scan_token(shell_token)
    check("aborted shell run: no harness processes survive", not stray_shell, str(stray_shell[:4]))

    listening.clear()
    for listener in listeners:
        listener.close()
    watcher.join(3)
    nout, _ = neighbour.communicate(timeout=180)
    check("neighbouring lifecycle unaffected by the shell runs",
          neighbour.returncode == 0 and b"FAIL" not in nout,
          nout.decode(errors="replace").strip().splitlines()[-1][:90] if nout.strip() else "no output")

    # 8. large-files --profile-control: the exact branches whose editor
    # processes were caught carrying the invoking session's pointers in a
    # clean clone (dict(os.environ) re-attaching XAUTHORITY/DISPLAY/
    # WAYLAND_DISPLAY/DBUS_STARTER_*/SESSION_MANAGER). Real installed
    # editor, real private X11, hostile synthetic input with LISTENING
    # decoys again — every large-* editor process visible in /proc during
    # the run must carry zero foreign variables, and the decoys zero
    # contacts.
    ctl_runtime = Path(tempfile.mkdtemp(prefix="npdecoyrt-", dir="/tmp"))
    ctl_listeners = []
    ctl_contacts = []
    for name in ("bus", "wayland-0"):
        listener = sockmod.socket(sockmod.AF_UNIX, sockmod.SOCK_STREAM)
        listener.bind(str(ctl_runtime / name))
        listener.listen(4)
        ctl_listeners.append(listener)
    ctl_stop = threading.Event()

    def ctl_watch():
        while not ctl_stop.is_set():
            for listener in ctl_listeners:
                listener.settimeout(0.2)
                try:
                    conn, _ = listener.accept()
                    ctl_contacts.append("contact")
                    conn.close()
                except sockmod.timeout:
                    pass
                except OSError:
                    return

    ctl_watcher = threading.Thread(target=ctl_watch, daemon=True)
    ctl_watcher.start()
    ctl_env = dict(os.environ)
    ctl_env.update(
        DISPLAY=":0", XAUTHORITY=str(ctl_runtime / "xauth"), WAYLAND_DISPLAY="wayland-0",
        DBUS_SESSION_BUS_ADDRESS="unix:path=" + str(ctl_runtime / "bus"),
        DBUS_STARTER_ADDRESS="unix:path=" + str(ctl_runtime / "bus"),
        DBUS_STARTER_BUS_TYPE="session", SESSION_MANAGER="foreign/ice")
    foreign_markers = {
        "XAUTHORITY": str(ctl_runtime / "xauth"),
        "DISPLAY": ":0",
        "WAYLAND_DISPLAY": "wayland-0",
        "DBUS_STARTER_ADDRESS": "unix:path=" + str(ctl_runtime / "bus"),
        "DBUS_STARTER_BUS_TYPE": "session",
        "SESSION_MANAGER": "foreign/ice",
    }
    control = subprocess.Popen([sys.executable, "-B", str(Path(__file__).resolve().parent / "large-files.py"),
                                "--profile-control"],
                               stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=ctl_env)
    seen_editor_envs = {}
    while control.poll() is None:
        for proc_entry in Path("/proc").iterdir():
            if not proc_entry.name.isdecimal():
                continue
            try:
                if proc_entry.stat().st_uid != os.getuid():
                    continue
                environ = (proc_entry / "environ").read_bytes().split(b"\0")
                if any(item.startswith(b"NPP_SESSION_TEST_STAGE=large-") for item in environ):
                    pid = int(proc_entry.name)
                    if pid not in seen_editor_envs:
                        seen_editor_envs[pid] = dict(
                            item.split(b"=", 1) for item in environ if b"=" in item)
            except (FileNotFoundError, PermissionError, ProcessLookupError):
                pass
        time.sleep(0.3)
    out, _ = control.communicate()
    ctl_stop.set()
    for listener in ctl_listeners:
        listener.close()
    ctl_watcher.join(3)
    ctl_text = out.decode(errors="replace")
    check("large-files profile-control passes under hostile input",
          control.returncode == 0 and "PASS" in ctl_text,
          (ctl_text.strip().splitlines() or ["no output"])[-1][:110])
    check("large-* editor processes observed in /proc", len(seen_editor_envs) >= 2,
          str(sorted(seen_editor_envs)))
    tainted = []
    for pid, environ in seen_editor_envs.items():
        for var, foreign in foreign_markers.items():
            if environ.get(var.encode()) == foreign.encode():
                tainted.append(f"{pid}:{var}")
    check("zero foreign session variables in large-* editor processes",
          not tainted, str(tainted[:4]))
    check("zero contacts with the decoy sockets during large-files",
          not ctl_contacts, str(len(ctl_contacts)))
    shutil.rmtree(ctl_runtime, ignore_errors=True)

    shutil.rmtree(scratch, ignore_errors=True)
    shutil.rmtree(shell_runtime, ignore_errors=True)
    artifact_count_after = len([p for p in Path("/tmp").iterdir()
                                if p.name.startswith(("npprt-", "npdbus-", "npdecoyrt-"))])
    check("no owned runtime/socket dirs leak inside the namespace",
          artifact_count_after == artifact_count_before,
          f"before={artifact_count_before} after={artifact_count_after}")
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
    # Start real servers through the hardened primitives inside the root the
    # parent handed over, report the marker, the runtime and the exact pids
    # of the ACTUAL children — then never clean up: the parent is about to
    # be SIGKILLed and verifies the parent-death binding against exactly
    # these reports, nothing self-invented.
    root = Path(sys.argv[2])
    root.mkdir(parents=True, exist_ok=True)
    env = pd.scrubbed_env()
    runtime = pd.private_profile(env, root)
    log = open(root / "x.log", "w+b")
    server, _ = pd.start_xvfb(env, log)
    bus, _ = pd.start_bus(env, root, runtime=runtime)
    print("marker " + env[pd.MARKER], flush=True)
    print("runtime " + str(runtime), flush=True)
    print("children %d %d" % (server.pid, bus.pid), flush=True)
    print("ready", flush=True)
    time.sleep(120)


if __name__ == "__main__":
    if len(sys.argv) > 1 and sys.argv[1] == "--lifecycle":
        sys.exit(lifecycle_subprocess())
    if len(sys.argv) > 1 and sys.argv[1] == "--crashme":
        crashme()
        sys.exit(0)
    sys.exit(main())
