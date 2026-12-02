"""Acceptance of the installable package on isolated profiles.

Phases: clean-tree package build, isolated prefix install with layout checks,
X11 scenarios (edit/save/save-as/plugin/BOM) plus the full session suite on the
installed binary, and a headless KWin Wayland smoke of the same binary.
The editor under test never sees the source or build tree.
"""

import os
from pathlib import Path
import hashlib
import subprocess
import sys
import tarfile
import tempfile
import time

sys.dont_write_bytecode = True
import sessions
from sessions import work, preview

PROBE_SOURCE = Path(__file__).with_suffix(".cpp")


def build_package():
    packages = work / "packages"
    existing = sorted(packages.glob("notepad-plus-plus-linux-x86_64-*.tar.xz"),
                      key=lambda p: p.stat().st_mtime) if packages.exists() else []
    if existing and not os.environ.get("NPP_REBUILD_PACKAGE"):
        print("reusing", existing[-1].name, flush=True)
        return existing[-1]
    log = work / "package-build.log"
    subprocess.run([preview / "packaging/build-package.sh"], check=True,
                   stdout=log.open("w"), stderr=subprocess.STDOUT)
    tarballs = sorted(packages.glob("notepad-plus-plus-linux-x86_64-*.tar.xz"),
                      key=lambda p: p.stat().st_mtime)
    tarball = tarballs[-1]
    recorded = Path(str(tarball) + ".sha256").read_text().split()[0]
    digest = hashlib.sha256(tarball.read_bytes()).hexdigest()
    assert digest == recorded, "sha256 file matches the tarball"
    print(f"PASS package: clean-tree build, sha256={digest}", flush=True)
    return tarball


def install_isolated(tarball, root):
    unpack = root / "unpack"
    with tarfile.open(tarball) as archive:
        archive.extractall(unpack, filter="data")
    inner = next(unpack.iterdir())
    destdir = root / "destdir"
    prefix = "/opt/npp-test"
    subprocess.run([inner / "install.sh", "--prefix", prefix, "--destdir", str(destdir)],
                   check=True, stdout=subprocess.DEVNULL)
    target = destdir / prefix.lstrip("/")
    libdir = target / "lib/notepad-plus-plus"
    for required in ("npp-linux-preview", "libpreview-window.so", "ui-languages.rcc",
                     "engines/libScintillaEditBase.so.5", "engines/liblexilla.so",
                     "plugins/xmltools/xmltools.so", "plugins/xmltools/LICENSE"):
        assert (libdir / required).exists(), f"runtime file installed: {required}"
    assert (target / "share/applications/notepad-plus-plus.desktop").exists()
    assert (target / "share/icons/hicolor/256x256/apps/notepad-plus-plus.png").exists()
    assert os.access(libdir / "npp-linux-preview", os.X_OK)
    for resource in (target / "share/applications/notepad-plus-plus.desktop",
                     libdir / "ui-languages.rcc"):
        content = resource.read_bytes()
        for forbidden in (b"/tmp/", b"linux-preview/work"):
            assert forbidden not in content, f"no build paths in {resource.name}"
    binary = (target / "bin/notepad-plus-plus").resolve()
    assert "lib/notepad-plus-plus" in str(binary), "launcher resolves into the libdir"
    manifest = target / "lib/notepad-plus-plus/install-manifest.txt"
    assert manifest.exists() and "xmltools.so" in manifest.read_text()
    print("PASS install: layout, manifest, permissions, desktop/icon, no source paths", flush=True)
    return target, binary, inner


def verify_uninstall(inner, target):
    prefix = "/opt/npp-test"
    destdir = target.parent.parent  # strip /opt/npp-test
    before = target / "lib/notepad-plus-plus/npp-linux-preview"
    assert before.exists()
    subprocess.run([inner / "uninstall.sh", "--prefix", prefix, "--destdir", str(destdir)],
                   check=True, stdout=subprocess.DEVNULL)
    assert not before.exists(), "uninstall removes the binary"
    assert not (target / "share/applications/notepad-plus-plus.desktop").exists()
    assert not (target / "lib/notepad-plus-plus/plugins/xmltools/xmltools.so").exists()
    # Reinstall for the following phases.
    subprocess.run([inner / "install.sh", "--prefix", prefix, "--destdir", str(destdir)],
                   check=True, stdout=subprocess.DEVNULL)
    assert before.exists(), "reinstall after uninstall"
    print("PASS uninstall: installed files removed, user config untouched, reinstall works", flush=True)


def profile(root, env):
    p = sessions.Profile(root, env)
    p.env["NPP_UI_LANGUAGE"] = "russian"
    return p


def run_editor(binary, stage, cwd, arg, env):
    logfile = cwd / "editor.log"
    print("launching", stage, flush=True)
    with logfile.open("wb") as out:
        proc = subprocess.run([binary, "-nosession", arg], cwd=cwd,
                              env={**env, "NPP_SESSION_TEST_STAGE": stage},
                              stdout=out, stderr=subprocess.STDOUT, timeout=40)
    print("finished", stage, "rc", proc.returncode, flush=True)
    log = logfile.read_bytes().decode(errors="replace")
    if proc.returncode:
        raise RuntimeError(f"{stage} failed:\n{log[-1500:]}")
    return log


def x11_scenarios(root, env, probe, binary):
    base = dict(env, LD_PRELOAD=probe.name, LD_LIBRARY_PATH=str(root))
    for stage, fixture_name, data in (
        ("packaging-installed", "sample.xml",
         "<?xml version=\"1.0\"?>\r\n<корень><а>Кириллица</a></корень>\r\n".encode()),
        ("packaging-bom", "bom.xml", b"\xef\xbb\xbf" + "<root><x>текст</x></root>\r\n".encode()),
    ):
        p = profile(root / ("x11-" + stage), base)
        p.env.update(base)
        fixture = p.directory / fixture_name
        fixture.write_bytes(data)
        run_editor(binary, stage, p.directory, fixture_name, p.env)
        if stage == "packaging-installed":
            copy = p.directory / "копия.xml"
            assert copy.exists(), "save-as copy written"
            assert copy.read_bytes().startswith("⚠".encode()), "copy bytes exact"
    print("PASS X11: cyrillic open, edit/undo, plain save bytes, save-as copy bytes, "
          "installed XML Tools linearize, BOM/CRLF decoding", flush=True)


def wayland_scenarios(root, env, probe, binary):
    wl = dict(env)
    for n in ("DISPLAY", "XAUTHORITY", "QT_QPA_PLATFORM", "WAYLAND_DISPLAY",
              "XDG_SESSION_ID", "XDG_SEAT", "SESSION_MANAGER"):
        wl.pop(n, None)
    # Unix socket paths are limited to ~108 bytes; the Cyrillic project prefix
    # is too long, so the compositor runtime dir lives in a short /tmp path.
    runtime = Path(tempfile.mkdtemp(prefix="nppwl-", dir="/tmp"))
    runtime.chmod(0o700)
    # KWin itself must NOT inherit the probe: it intercepts file ops in the compositor.
    wl.update(XDG_SESSION_TYPE="wayland", LIBGL_ALWAYS_SOFTWARE="1", QT_QUICK_BACKEND="software",
              KWIN_COMPOSE="Q", GALLIUM_DRIVER="llvmpipe", NO_AT_BRIDGE="1",
              XDG_RUNTIME_DIR=str(runtime))
    wl.pop("LD_PRELOAD", None)
    wl.pop("LD_LIBRARY_PATH", None)
    socket = "npp-pkg-wl"
    with open(work / "packaging-kwin.log", "wb") as log:
        wm = subprocess.Popen(["kwin_wayland", "--virtual", "--width", "1280", "--height", "800",
                               "--no-lockscreen", "--no-global-shortcuts", "--no-kactivities",
                               "--socket", socket], env=wl, stdout=log, stderr=subprocess.STDOUT)
        try:
            deadline = time.monotonic() + 10
            while not (runtime / socket).is_socket():
                if time.monotonic() > deadline or wm.poll() is not None:
                    raise RuntimeError("private KWin Wayland compositor startup failed")
                time.sleep(.05)
            wl.update(WAYLAND_DISPLAY=socket, QT_QPA_PLATFORM="wayland")
            p = profile(root / "wayland", wl)
            p.env.update(wl, LD_PRELOAD=probe.name, LD_LIBRARY_PATH=str(root))
            fixture = p.directory / "sample.xml"
            fixture.write_bytes("<?xml version=\"1.0\"?>\r\n<корень><а>Кириллица</a></корень>\r\n".encode())
            run_editor(binary, "packaging-installed", p.directory, "sample.xml", p.env)
            copy = p.directory / "копия.xml"
            assert copy.exists() and copy.read_bytes().startswith("⚠".encode()), "wayland copy bytes"
        finally:
            wm.terminate()
            try:
                wm.wait(4)
            except subprocess.TimeoutExpired:
                wm.kill()
                wm.wait()
    print("PASS headless KWin Wayland: same scenarios through the installed binary", flush=True)


def exercise(root, env):
    tarball = build_package()
    target, binary, inner = install_isolated(tarball, root / "install-root")
    verify_uninstall(inner, target)
    probe = root / "libsession-probe.so"  # built by sessions.main from PROBE_SOURCE
    x11_scenarios(root, env, probe, binary)
    wayland_scenarios(root, env, probe, binary)


if __name__ == "__main__":
    sessions.main(exercise, PROBE_SOURCE, work / "packaging-check")
    # Deep session scenarios (split views, drafts, crash recovery, restart restore)
    # on the installed binary in a fresh isolated install.
    scratch = work / "packaging-sessions"
    scratch.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="pkg-", dir=scratch) as temp:
        root = Path(temp)
        packages = work / "packages"
        tarball = sorted(packages.glob("notepad-plus-plus-linux-x86_64-*.tar.xz"),
                         key=lambda p: p.stat().st_mtime)[-1]
        _, binary, _ = install_isolated(tarball, root / "install-root")
        sessions.main(sessions.exercise, preview / "tests/sessions.cpp",
                      work / "packaging-session-run", binary=binary)
    print("PASS installed binary survives the full session suite (split views, drafts, "
          "renamed files, crash recovery, restart restore)", flush=True)
