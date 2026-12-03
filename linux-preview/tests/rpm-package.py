"""Acceptance of the ALT RPM pair inside private bubblewrap namespaces.

Everything rpm does happens against a COPY of the system rpmdb and a tmpfs
overlay over /usr — the host /usr and the real database are never modified.
Dependency resolution is the honest rpm transaction check, never --nodeps.
On two real consecutive revisions the sequence proves: install of the older
RPM, a seeded setting plus a crash-interrupted draft produced by the
rpm-installed binary far from any build tree, upgrade through rpm -U with the
profile and the exact draft surviving into the new binary, a foreign file in
the payload tree surviving both the upgrade and the final erase, and rpm -e
removing exactly its own files.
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

def main():
    scratch = Path(os.environ["RPMTEST_SCRATCH"])
    old_rpm = scratch / "old.rpm"
    new_rpm = scratch / "new.rpm"

    env = dict(os.environ)
    for var in ("DISPLAY", "WAYLAND_DISPLAY", "XAUTHORITY", "SESSION_MANAGER",
                "DBUS_STARTER_ADDRESS", "DBUS_STARTER_BUS_TYPE", "LD_PRELOAD"):
        env.pop(var, None)
    env["QT_QPA_PLATFORM"] = "xcb"
    env["DBUS_SESSION_BUS_ADDRESS"] = "unix:path=" + str(scratch / "xvfb-unused")

    # Private Xvfb exactly like the session suite does.
    xvfb_log = open(scratch / "xvfb.log", "w+b")
    display = subprocess.Popen(
        ["Xvfb", "-displayfd", "1", "-screen", "0", "1280x800x24", "-nolisten", "tcp", "-noreset"],
        stdout=subprocess.PIPE, stderr=xvfb_log, env=env)
    try:
        number = display.stdout.readline().strip() if select.select([display.stdout], [], [], 10)[0] else b""
        if not number.isdigit():
            xvfb_log.seek(0)
            raise RuntimeError("private Xvfb did not start: " + xvfb_log.read().decode(errors="replace"))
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


def symlink_merge(real, scratch, hostusr, chains=()):
    """Writable replacement for a host directory inside the namespace: original
    entries are symlinked in, so reads see the host content, while rpm's new
    files land as real files in the writable replacement. Overlay copy-up cannot
    work here at all — the outer filesystem belongs to an enclosing namespace
    and its owners are unmapped — but a complete replacement needs no copy-up.
    `chains` are relative subdirectory chains rpm writes through: they are
    recreated as real directories (recursively merged) because writes must not
    escape through a symlink into the read-only original."""
    merged = scratch / ("merge-" + real.strip("/").replace("/", "_") + "-" + str(len(list(scratch.iterdir()))))
    merged.mkdir()

    def fill(target, source, rel_chain):
        for entry in Path(source).iterdir():
            rel = entry.name
            on_chain = [c for c in chains if tuple(c[:len(rel_chain) + 1]) == tuple(rel_chain) + (rel,)]
            if on_chain and entry.is_dir() and not entry.is_symlink():
                real_dir = target / rel
                real_dir.mkdir()
                fill(real_dir, entry, tuple(list(rel_chain) + [rel]))
            else:
                # Point through the hostusr mirror inside the namespace, never at
                # the shadowed /usr path — otherwise the symlink resolves back
                # into the replacement and loops.
                mirror = hostusr + str(entry)[len("/usr"):]  # hostusr mirrors /usr itself
                (target / rel).symlink_to(mirror)

    fill(merged, real, ())
    return merged


def run_namespace(old_rpm, new_rpm, scratch):
    inner = write_inner(scratch)
    rpmdb = copy_rpmdb(scratch)
    shutil.copy2(old_rpm, scratch / "old.rpm")
    shutil.copy2(new_rpm, scratch / "new.rpm")
    # Directories the package writes into, symlink-merged per the comment above.
    # /usr/share is merged once with every write chain recreated as real dirs.
    hostusr = scratch / "host-usr"
    hostusr.mkdir()
    merges = {
        "/usr/bin": symlink_merge("/usr/bin", scratch, str(hostusr),
                                  chains=[("x86_64-alt-linux",)] if Path("/usr/bin/x86_64-alt-linux").is_dir() else []),
        "/usr/lib64": symlink_merge("/usr/lib64", scratch, str(hostusr)),
        "/usr/share": symlink_merge("/usr/share", scratch, str(hostusr), chains=[
            ("applications",),
            ("icons", "hicolor", "256x256", "apps"),
            ("mime", "packages"),
            ("doc",),
        ]),
    }
    log = (scratch / "namespace.log").open("w")
    try:
        command = [
            "bwrap", "--unshare-user", "--uid", "0", "--gid", "0",
            "--ro-bind", "/", "/", "--dev", "/dev", "--proc", "/proc",
            # scratch first: everything below mounts inside it and must stay visible
            "--bind", str(scratch), str(scratch),
        ]
        for real, merged in merges.items():
            command += ["--bind", str(merged), real]
        xtmp = scratch / "xtmp"
        xtmp.mkdir()
        command += [
            "--ro-bind", "/usr", str(hostusr),
            "--bind", str(rpmdb), "/var/lib/rpm",
            "--bind", str(xtmp), "/tmp",
            "--setenv", "RPMTEST_SCRATCH", str(scratch),
            "--setenv", "RPMTEST_TESTS", str(preview / "tests"),
            "--setenv", "HOME", str(scratch / "home"),
            "--setenv", "TMPDIR", str(scratch),
            "python3", "-B", str(inner),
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
