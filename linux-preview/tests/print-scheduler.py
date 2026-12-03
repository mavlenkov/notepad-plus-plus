"""Portable private CUPS scheduler for the print probe.

Starts a user-owned cupsd on a private unix socket with a single raw capturing
printer NppCapture, so print jobs can be validated physically without touching
any system queue. The cupsd binary comes from NPP_PRINT_TEST_CUPSD (an explicit
test binary the caller extracted); when unset the test is skipped by the caller.
Usage: print-scheduler.py <base-dir> — prints the socket path on stdout once up.
"""
import grp
import os
import signal
import pwd
import subprocess
import sys
import time
from pathlib import Path


def stop_child(proc: subprocess.Popen) -> None:
    """Terminate the child cupsd and reap it.

    Waits for the shutdown cupsd performs on SIGTERM; escalates to SIGKILL only
    if the daemon ignores termination past a bounded reactive wait. No fixed
    delay: the wait ends as soon as the process exits.
    """
    if proc.poll() is not None:
        return
    proc.terminate()
    try:
        proc.wait(timeout=10)
    except subprocess.TimeoutExpired:
        proc.kill()
        proc.wait()


_stop_requested = False


def _shutdown(signum, frame):
    # Only record the request: the main loop performs the shutdown. Popen.wait
    # holds the object's internal lock, so waiting on the child from inside the
    # signal handler would deadlock against the main thread already waiting.
    global _stop_requested
    _stop_requested = True


def start(base: Path, cupsd: str) -> tuple:
    base.mkdir(parents=True, exist_ok=True)
    for item in ('etc', 'spool', 'state', 'cache', 'tmp', 'log'):
        (base / item).mkdir(exist_ok=True)
    socket = base / 'state/cups.sock'
    capture = base / 'received.prn'
    programs = base / 'programs'
    programs.mkdir(exist_ok=True)
    for lib in ('daemon', 'filter', 'driver', 'monitor', 'notifier'):
        source = Path('/usr/lib/cups') / lib
        if source.exists() and not (programs / lib).exists():
            (programs / lib).symlink_to(source, target_is_directory=True)
    backends = programs / 'backend'
    backends.mkdir(exist_ok=True)
    receiver = backends / 'nppcapture'
    receiver.write_text(
        '#!/usr/bin/python3\nimport sys,shutil,os\nfrom pathlib import Path\n'
        'if len(sys.argv)<2: sys.exit(0)\n'
        'dest=Path(' + repr(str(capture)) + ')\n'
        'source=open(sys.argv[6],"rb") if len(sys.argv)>6 else sys.stdin.buffer\n'
        'with dest.with_suffix(".partial").open("wb") as target: shutil.copyfileobj(source,target)\n'
        'os.replace(dest.with_suffix(".partial"),dest)\n')
    receiver.chmod(0o755)
    user = pwd.getpwuid(os.getuid()).pw_name
    (base / 'etc/cups-files.conf').write_text(
        f'User {user}\nGroup {grp.getgrgid(os.getgid()).gr_name}\nSystemGroup sys\n'
        f'ServerRoot {base}/etc\nRequestRoot {base}/spool\nStateDir {base}/state\n'
        f'CacheDir {base}/cache\nTempDir {base}/tmp\nServerBin {programs}\n'
        'DataDir /usr/share/cups\nDocumentRoot /usr/share/doc/cups\nFileDevice Yes\n'
        f'AccessLog {base}/log/access\nErrorLog {base}/log/errors\nPageLog {base}/log/pages\n')
    config = base / 'etc/cupsd.conf'
    config.write_text(
        f'Listen {socket}\nServerName localhost\nBrowsing Off\nWebInterface No\n'
        'LogLevel warn\nMaxLogSize 0\nPreserveJobFiles Yes\n'
        '<Location />\n Order allow,deny\n Allow all\n</Location>\n'
        '<Policy default>\n <Limit All>\n  Order allow,deny\n  Allow all\n </Limit>\n</Policy>\n')
    (base / 'etc/printers.conf').write_text(
        '<DefaultPrinter NppCapture>\nInfo Isolated Notepad++ Print Acceptance\n'
        'DeviceURI nppcapture:/job\nState Idle\nAccepting Yes\nShared No\nJobSheets none none\n</DefaultPrinter>\n')
    output = (base / 'log/output').open('wb')
    env = dict(os.environ)
    env['CUPS_USER'] = user
    proc = subprocess.Popen([cupsd, '-f', '-c', str(config), '-s', str(base / 'etc/cups-files.conf')],
                            stdout=output, stderr=subprocess.STDOUT, env=env)
    return proc, socket, capture


def await_ready(proc: subprocess.Popen, socket: Path, base: Path) -> bool:
    """Wait for the private socket; False when a stop was requested first."""
    cutoff = time.monotonic() + 8
    while not socket.is_socket():
        if _stop_requested:
            return False
        if time.monotonic() > cutoff or proc.poll() is not None:
            raise RuntimeError('private cupsd did not start; see ' + str(base / 'log'))
        time.sleep(0.09)
    return True


def supervise(proc: subprocess.Popen) -> int:
    """0 when the stop was requested; nonzero when the queue died on its own —
    an unexpected death of the test queue must fail the test, not pass silently.
    """
    while not _stop_requested:
        try:
            child_rc = proc.wait(timeout=0.2)
        except subprocess.TimeoutExpired:
            continue
        return child_rc if child_rc and child_rc > 0 else 1
    return 0


if __name__ == '__main__':
    # If the invoking shell dies before reaping us, the kernel delivers SIGTERM
    # so the private cupsd can never become an immortal orphan (the harness
    # historically accumulated orphaned test cupsd processes this way).
    try:
        import ctypes
        ctypes.CDLL(None).prctl(1, signal.SIGTERM)  # PR_SET_PDEATHSIG
        if os.getppid() == 1:
            sys.exit(0)  # parent already gone before prctl was armed
    except (AttributeError, OSError):
        pass  # prctl unavailable: the shell-side wait still covers normal exits
    # Stop signals are registered before the child exists: every one of them —
    # including SIGHUP from a closing terminal — is a clean shutdown request,
    # never a bare death that would orphan cupsd. The handler only records the
    # request because waiting on the child inside it would deadlock on the
    # Popen internal lock already held by the waiting main thread.
    for signum in (signal.SIGTERM, signal.SIGINT, signal.SIGHUP):
        signal.signal(signum, _shutdown)
    # One finally guards the child for every path after the spawn: requested
    # stop, unexpected queue death, startup failure or any error in between.
    proc = None
    status = 1
    try:
        proc, socket, capture = start(Path(sys.argv[1]), os.environ['NPP_PRINT_TEST_CUPSD'])
        if await_ready(proc, socket, Path(sys.argv[1])):
            print(socket, flush=True)
            status = supervise(proc)
        else:
            status = 0  # stop requested before the scheduler became ready
    finally:
        if proc is not None:
            stop_child(proc)
    sys.exit(status)
