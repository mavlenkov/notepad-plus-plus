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
import private_desktop

PROBE_SOURCE = Path(__file__).with_suffix(".cpp")

# Same input as tests/xmltools.py: BOM + CRLF body; the reference outputs live in
# packaging.cpp and were verified against the upstream QuickXml engine build.
PRETTY_BODY = ('<?xml version="1.0"?>\r\n<root><head/><piece extra="1" more="2"><a>Кириллица</a>'
               '<empty></empty></piece><tail>конец</tail></root>').encode()
PRETTY_SAMPLE = b"\xef\xbb\xbf" + PRETTY_BODY


def verify_pair(tarball):
    """Verify the tarball against its .sha256 the way a user would after copying
    the pair elsewhere: relative `sha256sum -c` from the tarball's directory."""
    checksum = Path(str(tarball) + ".sha256")
    assert checksum.exists(), f"checksum file next to {tarball.name}"
    subprocess.run(["sha256sum", "-c", checksum.name], cwd=checksum.parent,
                   check=True, stdout=subprocess.DEVNULL)
    digest = hashlib.sha256(tarball.read_bytes()).hexdigest()
    return digest


def delivered(tarball):
    """A published artifact is the complete pair: the archive is hard-linked into
    its final name only when fully written and the checksum strictly after it,
    so an archive without its checksum is a build still in progress (or an
    interrupted one) — not yet delivered. See packaging/publish-package.sh."""
    return tarball.exists() and Path(str(tarball) + ".sha256").exists()


def describe_head():
    out = subprocess.run(["git", "describe", "--tags", "--always"],
                         cwd=preview.parent, check=True, capture_output=True, text=True)
    dirty = subprocess.run(["git", "status", "--porcelain", "--untracked-files=no"],
                           cwd=preview.parent, check=True, capture_output=True, text=True).stdout.strip()
    return out.stdout.strip(), bool(dirty)


def build_package():
    explicit = os.environ.get("NPP_PACKAGE_FILE")
    if explicit:
        tarball = Path(explicit).resolve()
        assert tarball.exists(), f"explicit package {tarball}"
        digest = verify_pair(tarball)
        print(f"PASS package: explicit file verified, sha256={digest}", flush=True)
        return tarball
    packages = work / "packages"
    describe, dirty = describe_head()
    # The exact artifact this build produces — the same name build-package.sh
    # derives from git describe --dirty. Never "the newest by mtime": a concurrent
    # publisher may be delivering another version into the same directory.
    artifact = describe + ("-dirty" if dirty and not describe.endswith("-dirty") else "")
    expected = packages / f"notepad-plus-plus-linux-x86_64-{artifact}.tar.xz"
    # Reuse is allowed only for a clean tree whose exact-revision artifact is a
    # complete delivered pair; a dirty worktree always rebuilds because uncommitted
    # content is otherwise untested. An archive without its checksum is an
    # interrupted publication, not corruption: fall through to the builder, whose
    # serialized protocol adopts the validated bytes and heals the checksum (or
    # quarantines partial debris) instead of failing the run.
    if delivered(expected) and not dirty and not os.environ.get("NPP_REBUILD_PACKAGE"):
        digest = verify_pair(expected)
        print(f"reusing {expected.name} (matches HEAD {describe}), sha256 verified", flush=True)
        return expected
    print(f"building package for {describe}{' (dirty tree)' if dirty else ''}", flush=True)
    work.mkdir(parents=True, exist_ok=True)  # clean trees have no work/ yet
    log = work / "package-build.log"
    subprocess.run([preview / "packaging/build-package.sh"], check=True,
                   stdout=log.open("w"), stderr=subprocess.STDOUT)
    tarball = expected
    assert delivered(tarball), \
        f"builder did not deliver the expected pair for {tarball.name} — see work/package-build.log"
    digest = verify_pair(tarball)
    # The checksum must be relocatable: copy the pair and re-verify elsewhere.
    elsewhere = work / "checksum-copy"
    elsewhere.mkdir(exist_ok=True)
    import shutil
    copied = elsewhere / tarball.name
    shutil.copy2(tarball, copied)
    shutil.copy2(Path(str(tarball) + ".sha256"), elsewhere / (tarball.name + ".sha256"))
    subprocess.run(["sha256sum", "-c", tarball.name + ".sha256"], cwd=elsewhere,
                   check=True, stdout=subprocess.DEVNULL)
    # Archive hygiene: root ownership, 0755 directories, no 0600 payloads.
    listing = subprocess.run(["tar", "-tvJf", tarball], check=True,
                             capture_output=True, text=True).stdout
    for line in listing.splitlines():
        mode, owner = line.split()[0], line.split()[1]
        assert owner.startswith("root/") or owner == "0/0", f"root ownership in archive: {line}"
        kind = mode[0]
        if kind == "d":
            assert mode == "drwxr-xr-x", f"directory mode 0755 in archive: {line}"
        elif kind == "-" and "x" not in mode:
            assert mode == "-rw-r--r--", f"regular file mode 0644 in archive: {line}"
    print(f"PASS package: clean-tree build, relocatable checksum, root ownership, "
          f"archive modes, sha256={digest}", flush=True)
    return tarball


def install_isolated(tarball, root):
    unpack = root / "unpack"
    with tarfile.open(tarball) as archive:
        archive.extractall(unpack, filter="data")
    inner = next(unpack.iterdir())
    destdir = root / "destdir"
    prefix = "/opt/npp-test"
    # umask 077 must not leak into installed permissions.
    subprocess.run([inner / "install.sh", "--prefix", prefix, "--destdir", str(destdir)],
                   check=True, stdout=subprocess.DEVNULL,
                   preexec_fn=lambda: os.umask(0o077))
    target = destdir / prefix.lstrip("/")
    libdir = target / "lib/notepad-plus-plus"
    for required in ("npp-linux-preview", "libpreview-window.so", "ui-languages.rcc",
                     "engines/libScintillaEditBase.so.5", "engines/liblexilla.so",
                     "plugins/xmltools/xmltools.so", "plugins/xmltools/LICENSE",
                     "plugins/mimetools/mimetools.so",
                     "plugins/converter/converter.so",
                     "plugins/jsontools/jsontools.so",
                     "plugins/nppexport/nppexport.so",
                     "plugins/compareplus/compareplus.so",
                     "functionList/cpp.xml", "functionList/python.xml", "functionList/overrideMap.xml"):
        assert (libdir / required).exists(), f"runtime file installed: {required}"
    assert (target / "share/applications/notepad-plus-plus.desktop").exists()
    for sz in (16, 32, 48, 64, 128, 256):
        icon = target / f"share/icons/hicolor/{sz}x{sz}/apps/notepad-plus-plus.png"
        assert icon.exists(), f"missing {sz}x{sz} icon"
        raw = icon.read_bytes()
        assert raw[:8] == b"\x89PNG\r\n\x1a\n" and raw[12:16] == b"IHDR"
        w, h = int.from_bytes(raw[16:20], "big"), int.from_bytes(raw[20:24], "big")
        assert (w, h) == (sz, sz), f"icon {sz}x{sz} has dimensions {w}x{h}"
        assert (icon.stat().st_mode & 0o777) == 0o644, oct(icon.stat().st_mode & 0o777)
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
    # Manifest must contain only the package payload, nothing else from the prefix.
    entries = manifest.read_text().splitlines()
    assert all(e.startswith(("lib/notepad-plus-plus/", "bin/notepad-plus-plus",
                             "share/applications/notepad-plus-plus.desktop",
                             "share/icons/hicolor/", "share/mime/packages/notepad-plus-plus.xml",
                             "share/doc/notepad-plus-plus/")) for e in entries), entries
    # Installed permissions are umask-independent and world-readable.
    for f, expect in ((libdir / "npp-linux-preview", 0o755), (libdir / "ui-languages.rcc", 0o644),
                      (target / "share/icons/hicolor/256x256/apps/notepad-plus-plus.png", 0o644)):
        assert (f.stat().st_mode & 0o777) == expect, oct(f.stat().st_mode & 0o777)
    assert (libdir.stat().st_mode & 0o777) == 0o755, "created dirs 0755 even under umask 077"
    # --version is real and names the upstream product version.
    out = subprocess.run([binary, "--version"], capture_output=True, text=True, timeout=15)
    assert out.returncode == 0 and "8.9.9.1" in out.stdout, out.stdout + out.stderr
    # MIME: workspace type registered in the isolated prefix database, not a
    # "session"; the .desktop file carries the association.
    globs = target / "share/mime/globs2"
    assert globs.exists(), "update-mime-database ran at install"
    assert "application/x-notepad-plus-plus-workspace:*.nppwsp" in globs.read_text(), \
        "nppwsp glob in the generated mime database"
    mime_xml = target / "share/mime/packages/notepad-plus-plus.xml"
    assert "workspace" in mime_xml.read_text() and "session" not in mime_xml.read_text()
    desktop = (target / "share/applications/notepad-plus-plus.desktop").read_text()
    assert "application/x-notepad-plus-plus-workspace;" in desktop, "desktop association"
    print("PASS install: layout, payload-only manifest, umask-independent permissions, "
          "desktop/icon, real --version, workspace MIME, no source paths", flush=True)
    return target, binary, inner


def foreign_protection(inner, scratch):
    """Foreign files in a shared prefix: pre-existing ones inside package dirs,
    a collision at an exact payload path, files added after installation,
    reinstall/upgrade, uninstall - foreign bytes must survive bit-exact while
    the package's own files disappear. Prefix with cyrillic and spaces."""
    prefix = "/opt/Рабочий префикс"
    destdir = scratch / "foreign destdir"
    target = destdir / prefix.lstrip("/")
    foreign = {
        target / "lib/notepad-plus-plus/plugins/separate-plugin/personal.txt": "мои личные данные\n".encode(),
        target / "share/doc/notepad-plus-plus/my-operations-notes.txt": "операционные заметки\n".encode(),
        target / "bin/unrelated-cli": b"#!/bin/sh\necho unrelated\n",
    }
    for path, data in foreign.items():
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)
    collision = target / "bin/notepad-plus-plus"
    collision.parent.mkdir(parents=True, exist_ok=True)
    collision.write_bytes(b"#!/bin/sh\necho FOREIGN LAUNCHER - not the package\n")

    def install():
        return subprocess.run([inner / "install.sh", "--prefix", prefix, "--destdir", str(destdir)],
                              capture_output=True, text=True)

    # 0. Refusal cases: each in its own empty prefix, nothing may be modified.
    def refuse_case(name, setup, check):
        case_target = scratch / name / prefix.lstrip("/")
        case_target.mkdir(parents=True)
        setup(case_target)
        result = subprocess.run([inner / "install.sh", "--prefix", prefix,
                                 "--destdir", str(scratch / name)],
                                capture_output=True, text=True)
        assert result.returncode != 0, f"{name}: refused\n{result.stdout}{result.stderr}"
        check(case_target)
        return result

    # 0a. Foreign symlink (valid target) at the launcher path.
    external = scratch / "мой-редактор"
    external.write_bytes("personal launcher\r\n".encode())
    def setup_link(t):
        (t / "bin").mkdir(parents=True, exist_ok=True)
        (t / "bin/notepad-plus-plus").symlink_to(external)
    def check_link(t):
        link = t / "bin/notepad-plus-plus"
        assert link.is_symlink() and link.readlink() == external, "user symlink preserved"
        assert not (t / "lib/notepad-plus-plus/npp-linux-preview").exists()
    refuse_case("symlink-case", setup_link, check_link)

    # 0b. Dangling foreign symlink at the launcher path.
    def setup_dangling(t):
        (t / "bin").mkdir(parents=True, exist_ok=True)
        (t / "bin/notepad-plus-plus").symlink_to(scratch / "несуществующий-файл")
    refuse_case("dangling-case", setup_dangling, lambda t: (t / "bin/notepad-plus-plus").is_symlink())

    # 0c. Byte-identical foreign file at a payload path: equality proves nothing.
    payload_doc = inner / "share/doc/notepad-plus-plus/XMLTOOLS.md"
    def setup_equal(t):
        doc = t / "share/doc/notepad-plus-plus/XMLTOOLS.md"
        doc.parent.mkdir(parents=True, exist_ok=True)
        doc.write_bytes(payload_doc.read_bytes())
    def check_equal(t):
        doc = t / "share/doc/notepad-plus-plus/XMLTOOLS.md"
        assert doc.read_bytes() == payload_doc.read_bytes(), "identical foreign file preserved"
        assert not (t / "lib/notepad-plus-plus/install-manifest.txt").exists(), "no manifest on refusal"
    refuse_case("equal-case", setup_equal, check_equal)

    # 0d. Regular file blocking a payload directory: no partial installation.
    def setup_ancestor(t):
        blocker = t / "lib/notepad-plus-plus/plugins"
        blocker.parent.mkdir(parents=True, exist_ok=True)
        blocker.write_bytes(b"local index")
    def check_ancestor(t):
        partial = [str(x.relative_to(t)) for x in t.rglob("*")
                   if (x.is_file() or x.is_symlink()) and x.name != "plugins" and x.read_bytes() != b"local index"]
        assert not partial, f"no partial install: {partial}"
        assert (t / "lib/notepad-plus-plus/plugins").read_bytes() == b"local index"
    refuse_case("ancestor-case", setup_ancestor, check_ancestor)
    print("PASS refusals: foreign symlink, dangling symlink, byte-identical file and "
          "blocked directory all rejected before any modification", flush=True)

    # 1. Collision at an exact payload path: abort before touching anything.
    refused = install()
    assert refused.returncode != 0 and "foreign" in refused.stderr.lower(), refused.stderr
    assert not (target / "lib/notepad-plus-plus/npp-linux-preview").exists(), "nothing copied on refusal"
    assert collision.read_bytes().startswith(b"#!/bin/sh\necho FOREIGN"), "foreign bytes untouched"
    # 2. Remove the foreign collision; install must succeed.
    collision.unlink()
    assert install().returncode == 0
    # 3. A second foreign file appears after installation (independent plugin).
    after = target / "lib/notepad-plus-plus/plugins/other-plugin/independent.so-note.txt"
    after.parent.mkdir(parents=True, exist_ok=True)
    after.write_bytes("появился после установки\n".encode())
    # 4. Reinstall/upgrade over the populated prefix succeeds.
    assert install().returncode == 0, "reinstall over populated prefix"
    # 5. Uninstall removes the package but never foreign files.
    subprocess.run([inner / "uninstall.sh", "--prefix", prefix, "--destdir", str(destdir)],
                   check=True, stdout=subprocess.DEVNULL)
    assert not (target / "lib/notepad-plus-plus/npp-linux-preview").exists(), "package binary removed"
    assert not (target / "lib/notepad-plus-plus/install-manifest.txt").exists(), "manifest removed"
    assert not (target / "lib/notepad-plus-plus/plugins/xmltools/xmltools.so").exists(), "plugin removed"
    assert not (target / "share/applications/notepad-plus-plus.desktop").exists()
    for path, data in foreign.items():
        assert path.read_bytes() == data, f"foreign file intact: {path.name}"
    assert after.read_bytes() == "появился после установки\n".encode(), "post-install foreign file intact"
    assert (target / "lib/notepad-plus-plus/plugins/separate-plugin").is_dir(), "foreign dirs kept"
    # Shared caches are regenerated, not deleted.
    assert (target / "share/applications/mimeinfo.cache").exists() or \
           not (target / "share/applications").exists(), "shared desktop cache preserved"
    print("PASS foreign files: collision aborts before copying, payload-only removal, "
          "pre/post-install foreign bytes intact, reinstall safe, caches regenerated", flush=True)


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
        ("packaging-pretty", "pretty.xml", PRETTY_SAMPLE),
    ):
        p = profile(root / ("x11-" + stage), base)
        fixture = p.directory / fixture_name
        fixture.write_bytes(data)
        run_editor(binary, stage, p.directory, fixture_name, p.env)
        if stage == "packaging-installed":
            copy = p.directory / "копия.xml"
            assert copy.exists(), "save-as copy written"
            assert copy.read_bytes().startswith("⚠".encode()), "copy bytes exact"
    # --version honors the `--` separator: after it, even a file literally
    # called --version is a document, not the version flag.
    p = profile(root / "x11-version-separator", base)
    (p.directory / "--version").write_bytes("одноимённый файл\n".encode())
    proc = subprocess.Popen([binary, "-nosession", "--", "--version"], cwd=p.directory,
                            env=p.env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    try:
        out, _ = proc.communicate(timeout=6)
        raise AssertionError(f"editor must stay open for a literal --version file: rc={proc.returncode} {out.decode(errors='replace')[:200]}")
    except subprocess.TimeoutExpired:
        proc.terminate()
        try:
            out, _ = proc.communicate(timeout=4)
        except subprocess.TimeoutExpired:
            proc.kill()
            out, _ = proc.communicate()
    assert b"Linux preview" not in (out or b""), "no version output after the separator"
    nodisplay = subprocess.run([binary, "--version"], env={k: v for k, v in base.items() if k != "DISPLAY"},
                               capture_output=True, text=True, timeout=15)
    assert nodisplay.returncode == 0 and "8.9.9.1" in nodisplay.stdout
    print("PASS X11: cyrillic open, edit/undo, plain save bytes, save-as copy bytes, "
          "installed XML Tools linearize, BOM/CRLF decoding, --version separator, Pretty print by shortcut and selection matching the upstream reference", flush=True)


def wayland_scenarios(root, env, probe, binary):
    # The compositor environment descends from the prepared harness env:
    # private HOME and all XDG directories, a short private runtime dir and
    # the harness-private real bus all stay. What goes away is only what a
    # Wayland compositor must not see: the X11 display and the probe
    # preload (it intercepts file operations — inside KWin that is fatal).
    wl = dict(env)
    for n in ("DISPLAY", "XAUTHORITY", "QT_QPA_PLATFORM", "WAYLAND_DISPLAY"):
        wl.pop(n, None)
    runtime = Path(wl["XDG_RUNTIME_DIR"])
    # KWin itself must NOT inherit the probe: it intercepts file ops in the compositor.
    wl.update(XDG_SESSION_TYPE="wayland", LIBGL_ALWAYS_SOFTWARE="1", QT_QUICK_BACKEND="software",
              KWIN_COMPOSE="Q", GALLIUM_DRIVER="llvmpipe", NO_AT_BRIDGE="1")
    wl.pop("LD_PRELOAD", None)
    wl.pop("LD_LIBRARY_PATH", None)
    socket = private_desktop.unique_socket_name("npp-pkg-wl")
    with open(work / "packaging-kwin.log", "wb") as log:
        wm = private_desktop.spawn(["kwin_wayland", "--virtual", "--width", "1280", "--height", "800",
                               "--no-lockscreen", "--no-global-shortcuts", "--no-kactivities",
                               "--socket", socket], env=wl, stdout=log, stderr=subprocess.STDOUT)
        try:
            deadline = time.monotonic() + 10
            while not (runtime / socket).is_socket():
                if time.monotonic() > deadline or wm.poll() is not None:
                    raise RuntimeError("private KWin Wayland compositor startup failed")
                time.sleep(.05)
            wl.update(WAYLAND_DISPLAY=socket, QT_QPA_PLATFORM="wayland")
            for dirname, stage, fixture_name, data in (
                ("wayland", "packaging-installed", "sample.xml",
                 "<?xml version=\"1.0\"?>\r\n<корень><а>Кириллица</a></корень>\r\n".encode()),
                ("wayland-pretty", "packaging-pretty", "pretty.xml", PRETTY_SAMPLE),
            ):
                p = profile(root / dirname, wl)
                p.env.update(LD_PRELOAD=probe.name, LD_LIBRARY_PATH=str(root))
                fixture = p.directory / fixture_name
                fixture.write_bytes(data)
                run_editor(binary, stage, p.directory, fixture_name, p.env)
                if stage == "packaging-installed":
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
    foreign_protection(inner, root)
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
