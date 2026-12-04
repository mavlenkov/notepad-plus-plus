"""Acceptance of the ALT RPM pair inside private bubblewrap namespaces.

Everything rpm does happens against a COPY of the system rpmdb and a
symlink-merged writable replacement of the payload directories — the host
/usr and the real database are never modified, and the driver proves that
isolation (private db identity, no write leak into the host mirror,
namespaced root) before any rpm transaction runs. Dependency resolution is
the honest rpm transaction check, never --nodeps. A pre-installed instance
of the package in the copied database (host installation or seeded baseline)
is removed inside the private layer only and the exact starting state is
restored afterwards. The whole private layer lives at a fixed namespace
location, so the checkout may sit anywhere — including a clean clone under
a space/cyrillic-named /tmp path. On two real consecutive revisions the
sequence proves: install of the older RPM, a seeded setting plus a
crash-interrupted draft produced by the rpm-installed binary far from any
build tree, upgrade through rpm -U with the profile and the exact draft
surviving into the new binary, a foreign file in the payload tree surviving
both the upgrade and the final erase, and rpm -e removing exactly its own
files.
"""

import os
from pathlib import Path
import re
import shutil
import signal
import subprocess
import sys
import tempfile
import time

sys.dont_write_bytecode = True
import sessions
from sessions import work, preview
import upgrade
from upgrade import CONTENT, MARKER, DOCUMENT

PROBE_SOURCE = upgrade.PROBE_SOURCE

INNER = r'''
import os
from pathlib import Path
import re
import select
import signal
import subprocess
import sys
import tempfile
import time

sys.dont_write_bytecode = True
sys.path.insert(0, os.environ["RPMTEST_TESTS"])
import upgrade
from upgrade import CONTENT, MARKER, DOCUMENT, Profile
import private_desktop

QF = "%{NAME}-%{VERSION}-%{RELEASE}.%{ARCH}"

def query_installed():
    q = subprocess.run(["rpm", "-q", "--qf", QF, "notepad-plus-plus"], capture_output=True, text=True)
    return q.stdout.strip() if q.returncode == 0 else None

def query_file(rpmfile):
    q = subprocess.run(["rpm", "-qp", "--qf", QF, str(rpmfile)], capture_output=True, text=True)
    return q.stdout.strip() if q.returncode == 0 else None

def main():
    scratch = Path(os.environ["RPMTEST_SCRATCH"])
    old_rpm = scratch / "old.rpm"
    new_rpm = scratch / "new.rpm"

    # Isolation proofs BEFORE any rpm mutation: the database must be the private
    # copy bind-mounted over /var/lib/rpm, writes into /usr must not leak into
    # the read-only host mirror, and this root must be a namespaced one. If any
    # of that is not true the harness wiring is broken and no rpm transaction
    # may run at all — the host system must stay exactly as it is.
    assert os.path.samefile("/var/lib/rpm", scratch / "rpmdb"), \
        "/var/lib/rpm is not the private copy — refusing to touch rpm"
    probe_file = Path("/usr/bin/.npp-rpm-isolation-probe")
    probe_file.write_bytes(b"probe")
    leaked = (scratch / "host-usr" / "bin" / ".npp-rpm-isolation-probe").exists()
    probe_file.unlink()
    assert not leaked, "writes into /usr escape into the host mirror — refusing rpm transactions"
    uid_map = Path("/proc/self/uid_map").read_text().split()
    assert len(uid_map) == 3 and uid_map[0] == "0" and uid_map[2] == "1", \
        "not a namespaced root — refusing rpm transactions"

    # Honest starting position: the copied database may already carry the
    # package — a host-installed instance or a seeded baseline of either
    # revision. rpm -U of the older package would then refuse as
    # already-installed or a downgrade and prove nothing. The pre-installed
    # instance is therefore removed first, inside this private layer only:
    # both the database and the payload tree it acts on are throwaway copies.
    # The exact starting state is restored at the end of the test.
    baseline = query_installed()
    if baseline:
        remove = subprocess.run(["rpm", "-e", "notepad-plus-plus"], capture_output=True, text=True)
        assert remove.returncode == 0, \
            f"private baseline erase failed:\n{remove.stdout}\n{remove.stderr}"
        assert query_installed() is None, "baseline still present after the private erase"
        print(f"baseline {baseline} removed inside the private layer only", flush=True)

    env = dict(os.environ)
    for var in ("DISPLAY", "WAYLAND_DISPLAY", "XAUTHORITY", "SESSION_MANAGER",
                "DBUS_STARTER_ADDRESS", "DBUS_STARTER_BUS_TYPE", "LD_PRELOAD"):
        env.pop(var, None)
    env["QT_QPA_PLATFORM"] = "xcb"
    env["DBUS_SESSION_BUS_ADDRESS"] = "unix:path=" + str(scratch / "xvfb-unused")

    # Private Xvfb exactly like the session suite does.
    xvfb_log = open(scratch / "xvfb.log", "w+b")
    display = private_desktop.spawn(
        ["Xvfb", "-displayfd", "1", "-screen", "0", "1280x800x24", "-nolisten", "tcp", "-noreset"],
        stdout=subprocess.PIPE, stderr=xvfb_log, env=env)
    try:
        number = display.stdout.readline().strip() if select.select([display.stdout], [], [], 10)[0] else b""
        if private_desktop.valid_display_number(number) is None:
            xvfb_log.seek(0)
            raise RuntimeError("private Xvfb did not yield a usable nonzero display: " + xvfb_log.read().decode(errors="replace"))
        env["DISPLAY"] = ":" + number.decode()
        env["LD_PRELOAD"] = "librpm-probe.so"
        env["LD_LIBRARY_PATH"] = str(scratch / "probe")

        # 1. Honest install of the older RPM: rpm resolves dependencies itself.
        install = subprocess.run(["rpm", "-Uvh", "--nosignature", "--ignoresize", str(scratch / "old.rpm")],
                                 capture_output=True, text=True)
        assert install.returncode == 0, f"rpm -U of the older package failed:\n{install.stdout}\n{install.stderr}"
        binary = Path("/usr/bin/notepad-plus-plus")
        assert binary.exists(), "rpm payload did not land in the namespace /usr"
        real = binary.resolve()
        assert real.read_bytes()[:4] == b"\x7fELF", "installed binary is the ELF payload"

        # The binary runs from its own prefix only: hide any chance of build-tree
        # resources by construction — the namespace simply has no such tree.
        version = subprocess.run([str(binary), "--version"], capture_output=True, text=True,
                                 timeout=15, env=dict(env, QT_QPA_PLATFORM="offscreen"))
        assert version.returncode == 0 and "8.9.9.1" in version.stdout, version.stderr
        print(f"installed: {version.stdout.strip()}", flush=True)

        # Foreign file inside the payload tree, planted before any transactions.
        foreign = Path("/usr/lib64/notepad-plus-plus/plugins/separate-plugin/personal.txt")
        foreign.parent.mkdir(parents=True, exist_ok=True)
        foreign.write_bytes("мои личные данные плагина\n".encode())

        # 2. Seed + crash-interrupted draft produced by the rpm-installed binary.
        p = Profile(scratch / "profile", env)
        (p.directory / DOCUMENT).write_bytes(CONTENT)
        editor_len = len(CONTENT) - 3
        p.run(str(binary), "upgrade-seed", 60, DOCUMENT,
              extra_env={"NPP_SEED_LEN": str(editor_len)})
        ini = p.config.read_text(encoding="utf-8")
        assert re.search(r"^Zoom=2$", ini, re.M), f"zoom persisted by the rpm binary:\n{ini}"

        env_run = dict(p.env, NPP_SESSION_TEST_STAGE="upgrade-draft", NPP_SEED_LEN=str(editor_len),
                       NPP_DRAFT_MARKER=MARKER.decode())
        log = (p.directory / "upgrade-draft.log").open("wb")
        app = subprocess.Popen([str(binary), DOCUMENT], env=env_run, cwd=p.directory,
                               stdout=log, stderr=subprocess.STDOUT)
        try:
            deadline = time.monotonic() + 90
            while time.monotonic() < deadline:
                if app.poll() is not None:
                    raise RuntimeError(f"draft: editor exited before the kill, rc={app.returncode}")
                if p.backup_with_edit():
                    break
                time.sleep(0.2)
            else:
                raise RuntimeError("draft: exact snapshot backup never appeared")
            app.kill()
            assert app.wait(timeout=10) == -signal.SIGKILL
        finally:
            log.close()
            if app.poll() is None:
                app.kill()
                app.wait()

        # 3. Upgrade through rpm -U: dependencies re-checked, payload replaced.
        upgrade_rc = subprocess.run(["rpm", "-Uvh", "--nosignature", "--ignoresize", str(scratch / "new.rpm")],
                                    capture_output=True, text=True)
        assert upgrade_rc.returncode == 0, f"rpm -U upgrade failed:\n{upgrade_rc.stdout}\n{upgrade_rc.stderr}"
        assert foreign.read_bytes() == "мои личные данные плагина\n".encode(), \
            "foreign plugin file intact across rpm -U"

        # 4. The new binary on the old profile recovers the exact draft.
        expectation = scratch / "verify-expectation.bin"
        expectation.write_bytes(CONTENT[3:] + b"\r\n" + MARKER)
        p.run(str(binary), "upgrade-verify", 60,
              extra_env={"NPP_VERIFY_LEN": str(editor_len + len(b"\r\n") + len(MARKER)),
                         "NPP_EXPECT_ZOOM": "2",
                         "NPP_EXPECT_EDITOR": str(expectation)})
        print("PASS rpm upgrade: profile, zoom setting and the exact crash draft "
              "survive rpm -U into the new binary", flush=True)

        # 5. Erase: rpm removes exactly its own files.
        erase = subprocess.run(["rpm", "-e", "notepad-plus-plus"], capture_output=True, text=True)
        assert erase.returncode == 0, f"rpm -e failed:\n{erase.stdout}\n{erase.stderr}"
        assert foreign.read_bytes() == "мои личные данные плагина\n".encode(), \
            "foreign file survives rpm -e"
        assert not Path("/usr/bin/notepad-plus-plus").exists(), "package symlink removed"
        assert not (Path("/usr/lib64/notepad-plus-plus") / "npp-linux-preview").exists(), \
            "package payload removed"
        ghost = subprocess.run(["rpm", "-q", "notepad-plus-plus"], capture_output=True, text=True)
        assert ghost.returncode != 0, "package absent from the rpmdb copy after erase"
        print("PASS rpm erase: own files removed, foreign file intact, rpmdb consistent", flush=True)

        # Restore the exact starting state of this private layer. The seeded
        # baselines of the documented verification placements are always members
        # of the pair under test, so the same rpm file reproduces the starting
        # package byte-for-byte; a foreign baseline version matches neither and
        # the throwaway layer simply finishes clean (nothing real is lost — the
        # host was never touched).
        if baseline:
            for candidate in (old_rpm, new_rpm):
                if query_file(candidate) == baseline:
                    restore = subprocess.run(["rpm", "-Uvh", "--nosignature", "--ignoresize", str(candidate)],
                                             capture_output=True, text=True)
                    assert restore.returncode == 0, \
                        f"baseline restore failed:\n{restore.stdout}\n{restore.stderr}"
                    assert query_installed() == baseline, \
                        "restored package does not match the starting baseline"
                    print(f"PASS baseline restored: {baseline} installed again in the private layer", flush=True)
                    break
            else:
                print(f"NOTE baseline {baseline} matches neither rpm of the pair — "
                      "the throwaway layer finishes clean", flush=True)
    finally:
        display.terminate()
        display.wait(timeout=8)
    print("PASS rpm-package: install, dependency-checked upgrade with profile/draft "
          "survival and precise erase in a private namespace", flush=True)

main()
'''


def write_inner(scratch):
    inner = scratch / "inner-driver.py"
    inner.write_text(INNER, encoding="utf-8")
    return inner


def compile_probe(scratch):
    scintilla = preview.parent / "scintilla"
    probe_dir = scratch / "probe"
    probe_dir.mkdir()
    probe = probe_dir / "librpm-probe.so"
    subprocess.run(["c++", "-std=c++17", "-fPIC", "-shared", "-Wall", "-Wextra", "-DSCINTILLA_QT=1",
                    "-I" + str(scintilla / "qt/ScintillaEditBase"), "-I" + str(scintilla / "include"),
                    "-I" + str(scintilla / "src"), "-I" + str(preview.parent / "PowerEditor/src"),
                    str(PROBE_SOURCE), "@" + str(work / "qt-widgets.flags"),
                    "-o", probe], check=True)
    return probe


def copy_rpmdb(scratch):
    target = scratch / "rpmdb"
    shutil.copytree("/var/lib/rpm", target, symlinks=True)
    return target


def symlink_merge(real, scratch, hostusr, chains=(), exclude=()):
    """Writable replacement for a host directory inside the namespace: original
    entries are symlinked in, so reads see the host content, while rpm's new
    files land as real files in the writable replacement. Overlay copy-up cannot
    work here at all — the outer filesystem belongs to an enclosing namespace
    and its owners are unmapped — but a complete replacement needs no copy-up.
    `chains` are relative subdirectory chains rpm writes through: they are
    recreated as real directories (recursively merged) because writes must not
    escape through a symlink into the read-only original. `exclude` is a set of
    relative paths (tuples) that must NOT be mirrored at all — the payload
    paths of the package under test itself: the private layer owns them, so a
    host-installed instance can neither conflict with the honest install (a
    mirror symlink into the read-only original is not a directory rpm may
    chmod) nor be endangered by any transaction."""
    merged = scratch / ("merge-" + real.strip("/").replace("/", "_") + "-" + str(len(list(scratch.iterdir()))))
    merged.mkdir()
    excluded = {tuple(e) for e in exclude}

    def fill(target, source, rel_chain):
        for entry in Path(source).iterdir():
            rel = entry.name
            rel_path = tuple(list(rel_chain) + [rel])
            if rel_path in excluded:
                continue
            on_chain = [c for c in chains if tuple(c[:len(rel_chain) + 1]) == rel_path]
            if on_chain and entry.is_dir() and not entry.is_symlink():
                real_dir = target / rel
                real_dir.mkdir()
                fill(real_dir, entry, rel_path)
            else:
                # Point through the hostusr mirror inside the namespace, never at
                # the shadowed /usr path — otherwise the symlink resolves back
                # into the replacement and loops.
                mirror = hostusr + str(entry)[len("/usr"):]  # hostusr mirrors /usr itself
                (target / rel).symlink_to(mirror)

    fill(merged, real, ())
    return merged


# Fixed location of the private layer INSIDE the namespace. Everything the
# namespace needs is reached exclusively through this path — never through the
# host location of the checkout, which may sit under /tmp (a normal place for a
# clean clone) and would be shadowed by the private /tmp bind, breaking the
# mirror symlinks and even the interpreter itself. /run is a fresh tmpfs in the
# namespace, so bubblewrap can create the missing mount-point parents there.
NS = "/run/npp-rpm-check"


def run_namespace(old_rpm, new_rpm, scratch):
    inner = write_inner(scratch)
    rpmdb = copy_rpmdb(scratch)
    shutil.copy2(old_rpm, scratch / "old.rpm")
    shutil.copy2(new_rpm, scratch / "new.rpm")
    # The python modules the inner driver imports (upgrade, plus its own import
    # chain sessions/packaging): byte-exact copies inside the scratch, so the
    # imports resolve through the fixed namespace path wherever the checkout
    # itself lives — home directory or a space/cyrillic-named /tmp clone.
    pylib = scratch / "pylib"
    pylib.mkdir()
    for module in ("sessions.py", "upgrade.py", "packaging.py"):
        shutil.copy2(preview / "tests" / module, pylib / module)
    # Directories the package writes into, symlink-merged per the comment above.
    # /usr/share is merged once with every write chain recreated as real dirs.
    # Symlink targets point at the mirror through its FIXED NAMESPACE path —
    # they are resolved only inside the namespace, where the host layout of
    # the checkout is irrelevant.
    hostusr = scratch / "host-usr"
    hostusr.mkdir()
    hostusr_ns = NS + "/host-usr"
    # Payload paths of the package itself, per merged root: the private layer
    # owns them — they are never mirrored from the host (see symlink_merge).
    listing = subprocess.run(["rpm", "-qpl", str(old_rpm)], capture_output=True, text=True)
    assert listing.returncode == 0, f"cannot list the package payload: {listing.stderr}"
    payload_roots = ("/usr/bin", "/usr/lib64", "/usr/share")
    exclusions = {root: set() for root in payload_roots}
    for path in listing.stdout.split():
        for root in payload_roots:
            if path.startswith(root + "/"):
                exclusions[root].add(tuple(Path(path).relative_to(root).parts))
    merges = {
        "/usr/bin": symlink_merge("/usr/bin", scratch, hostusr_ns,
                                  chains=[("x86_64-alt-linux",)] if Path("/usr/bin/x86_64-alt-linux").is_dir() else [],
                                  exclude=exclusions["/usr/bin"]),
        "/usr/lib64": symlink_merge("/usr/lib64", scratch, hostusr_ns, exclude=exclusions["/usr/lib64"]),
        "/usr/share": symlink_merge("/usr/share", scratch, hostusr_ns, chains=[
            ("applications",),
            ("icons", "hicolor", "256x256", "apps"),
            ("mime", "packages"),
            ("doc",),
        ], exclude=exclusions["/usr/share"]),
    }
    log = (scratch / "namespace.log").open("w")
    try:
        command = [
            "bwrap", "--unshare-user", "--uid", "0", "--gid", "0",
            "--ro-bind", "/", "/", "--dev", "/dev", "--proc", "/proc",
            # A writable fresh /run first: the fixed private root is created in
            # it, and every later bind source is addressed through that fixed
            # path — independent of where the host checkout is, and immune to
            # the /tmp shadowing below.
            "--tmpfs", "/run",
            "--bind", str(scratch), NS,
        ]
        # Bind SOURCES stay host paths: bubblewrap resolves them against the
        # host filesystem at setup time, so the /tmp shadowing below cannot
        # affect them. Only what is dereferenced lazily INSIDE the namespace —
        # the mirror symlink targets, the environment, the interpreter argv —
        # uses the fixed namespace path.
        for real, merged in merges.items():
            command += ["--bind", str(merged), real]
        xtmp = scratch / "xtmp"
        xtmp.mkdir()
        command += [
            "--ro-bind", "/usr", hostusr_ns,
            "--bind", str(rpmdb), "/var/lib/rpm",
            "--bind", str(xtmp), "/tmp",
            "--setenv", "RPMTEST_SCRATCH", NS,
            "--setenv", "RPMTEST_TESTS", NS + "/pylib",
            "--setenv", "HOME", NS + "/home",
            "--setenv", "TMPDIR", NS,
            "python3", "-B", NS + "/" + inner.name,
        ]
        result = subprocess.run(command, stdout=log, stderr=subprocess.STDOUT, timeout=600)
        return result.returncode
    finally:
        log.close()


def resolve_pair():
    old = os.environ.get("NPP_RPM_OLD")
    new = os.environ.get("NPP_RPM_NEW")
    if old and new:
        return Path(old).resolve(), Path(new).resolve()
    rpm_dir = work / "packages" / "rpm"
    tarballs = sorted((work / "packages").glob("notepad-plus-plus-linux-x86_64-*.tar.xz"))
    built = {}
    for tarball in tarballs:
        parsed = upgrade.parse_describe(tarball.name)
        if parsed:
            built[parsed] = tarball
    versions = sorted(built)
    assert len(versions) >= 2, "need two revision tarballs to build the rpm pair"
    toolchain = Path(os.environ.get("NPP_RPMBUILD_TC", "/tmp/rpmbuild-toolchain"))
    assert (toolchain / "root/usr/bin/rpmbuild").exists(), \
        f"private rpmbuild toolchain missing — run packaging/fetch-rpmbuild.sh first ({toolchain})"
    pair = []
    for version in versions[-2:]:
        tarball = built[version]
        rpm_dir.mkdir(parents=True, exist_ok=True)
        result = subprocess.run([preview / "packaging/build-rpm.sh", str(tarball), str(toolchain)],
                                capture_output=True, text=True)
        assert result.returncode == 0, f"build-rpm failed:\n{result.stdout}\n{result.stderr}"
        path = Path([line.split("RPM: ")[1] for line in result.stdout.splitlines()
                     if line.startswith("RPM: ")][-1])
        pair.append(path)
    return pair


def main():
    subprocess.run([preview / "run.sh", "--build-only"], check=True,
                   stdout=subprocess.DEVNULL)
    old_rpm, new_rpm = resolve_pair()
    print(f"rpm pair: {old_rpm.name} -> {new_rpm.name}", flush=True)
    scratch_root = work / "rpm-check"
    scratch_root.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="rpm-", dir=scratch_root) as temp:
        scratch = Path(temp)
        (scratch / "home").mkdir()
        compile_probe(scratch)
        rc = run_namespace(old_rpm, new_rpm, scratch)
        tail = (scratch / "namespace.log").read_text(errors="replace")[-3000:]
        print(tail, flush=True)
        assert rc == 0, f"namespace verification failed rc={rc} — see the log tail above"
    print("PASS rpm-package: real rpm -U/-e on two revisions in a private namespace, "
          "dependency-checked, profile and exact draft preserved", flush=True)


if __name__ == "__main__":
    main()
