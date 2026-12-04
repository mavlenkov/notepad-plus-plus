"""Upgrade path acceptance: installing the next package over the previous one.

The agreed first-release update mechanism is a plain reinstall of the newer
tarball into the same prefix (the built-in WinGUp updater is a deferred
boundary, see PORTING.md). On two real local packages, in one temporary
prefix WITH A SPACE and an isolated profile, this driver verifies:
  * --version changes to the newer build;
  * a user setting changed through the old build's menu survives;
  * the regular document, the session state (reopened tab) and the unsaved
    crash-draft written by the old build are exact in the new build;
  * a foreign plugin file inside the package directory survives the upgrade.

No network, no publication: the NEW package is the current HEAD artifact of
the standard package build; the OLD one is a strictly earlier artifact of the
same version line, built from the local git history (parent revision) when no
second package exists yet — a clean tree with a single tarball works.
NPP_UPGRADE_OLD / NPP_UPGRADE_NEW override both for manual runs.
"""

import hashlib
import os
from pathlib import Path
import re
import signal
import subprocess
import sys
import tarfile
import tempfile
import time
from xml.etree import ElementTree

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent))
import sessions
import packaging
from sessions import work, preview
import private_desktop

PROBE_SOURCE = Path(__file__).with_suffix(".cpp")

PREFIX = "/opt/upgrade test"  # a space in the prefix is part of the test
MARKER = "черновик-обновления".encode()

DOCUMENT = "документ.txt"
CONTENT = b"\xef\xbb\xbf" + "первая строка\r\nвторая строка с кириллицей\r\nтретья строка\r\n".encode()


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def verify_pair(tarball):
    """Strict verification for artifacts the caller explicitly chose: a missing
    sidecar means the publication never completed (or is still in flight) and a
    checksum mismatch means corrupted bytes — both reject the path with the
    reason spelled out instead of silently falling back to another artifact."""
    checksum = Path(str(tarball) + ".sha256")
    assert checksum.exists(), \
        f"no checksum next to {tarball.name}: the publication of this artifact was interrupted " \
        f"or is still in progress — it is not a deliverable pair; finish or remove it first"
    result = subprocess.run(["sha256sum", "-c", checksum.name], cwd=checksum.parent,
                            capture_output=True)
    assert result.returncode == 0, \
        f"checksum mismatch for explicitly selected {tarball.name}: " \
        f"{result.stderr.decode(errors='replace').strip()}"


def delivered(tarball):
    """A published artifact is the complete pair: build-package.sh hard-links the
    finished archive into its final name atomically and only then publishes the
    checksum, so an archive without its checksum is a build still in progress
    (or an interrupted one) — not yet delivered, never corruption. Readers skip
    it instead of opening or rejecting it."""
    return tarball.exists() and Path(str(tarball) + ".sha256").exists()


def parse_describe(name):
    match = re.search(r"-v([\d.]+)-(\d+)-g[0-9a-f]+\.tar\.xz$", name)
    if not match:  # dirty artifacts never match: they end with -dirty.tar.xz
        return None
    return tuple(int(x) for x in match.group(1).split(".")), int(match.group(2))


def git(*args):
    return subprocess.run(["git", "-C", str(preview.parent), *args],
                          check=True, capture_output=True, text=True).stdout.strip()


def build_parent_package():
    """No second local package of the line yet: prepare the honest previous one
    from the local git history — the parent commit of HEAD, built by the same
    packaging script from a local clone. No network, no version substitution:
    the resulting artifact is a real build of the real previous revision."""
    parent = git("rev-parse", "HEAD~1")
    describe = git("describe", "--tags", "--always", parent)
    expected = work / "packages" / f"notepad-plus-plus-linux-x86_64-{describe}.tar.xz"
    if expected.exists() and delivered(expected):
        verify_pair(expected)
        print(f"reusing previous-version package {expected.name}", flush=True)
        return expected
    print(f"no second local package: building the parent revision {describe} "
          f"from the local git history (one-time per version advance)", flush=True)
    with tempfile.TemporaryDirectory(prefix="upgrade-parent-", dir=str(work)) as temp:
        clone = Path(temp) / "clone"
        subprocess.run(["git", "clone", "-q", "--no-hardlinks", str(preview.parent), str(clone)],
                       check=True)
        subprocess.run(["git", "-C", str(clone), "checkout", "-q", parent], check=True)
        work.mkdir(parents=True, exist_ok=True)
        log = (work / "upgrade-parent-build.log").open("w")
        try:
            subprocess.run([preview / "packaging/build-package.sh", str(clone)],
                           check=True, stdout=log, stderr=subprocess.STDOUT)
        finally:
            log.close()
    assert expected.exists(), \
        f"parent build did not produce {expected.name} — see work/upgrade-parent-build.log"
    verify_pair(expected)
    return expected


def prepare_pair():
    """The NEW package is always the current HEAD artifact — never an accidentally
    stale one; the OLD package is a strictly earlier artifact of the same version
    line, built from the local git history when none exists yet. Explicit
    NPP_UPGRADE_OLD/NPP_UPGRADE_NEW paths are honored for manual runs."""
    old = os.environ.get("NPP_UPGRADE_OLD")
    new = os.environ.get("NPP_UPGRADE_NEW")
    if old and new:
        return Path(old).resolve(), Path(new).resolve()
    new_tarball = packaging.build_package()
    parsed = parse_describe(new_tarball.name)
    assert parsed, f"current package name does not parse: {new_tarball.name}"
    tag, count = parsed
    earlier = {}
    for tarball in (work / "packages").glob("notepad-plus-plus-linux-x86_64-*.tar.xz"):
        other = parse_describe(tarball.name)
        if other and other[0] == tag and other[1] < count and delivered(tarball):
            earlier[other[1]] = tarball
    if earlier:
        old_tarball = earlier[sorted(earlier)[-1]]
        verify_pair(old_tarball)
    else:
        old_tarball = build_parent_package()
    assert old_tarball != new_tarball
    return old_tarball, new_tarball


def install(inner, destdir):
    result = subprocess.run([inner / "install.sh", "--prefix", PREFIX, "--destdir", str(destdir)],
                            capture_output=True, text=True)
    assert result.returncode == 0, f"install failed:\n{result.stdout}{result.stderr}"


def unpack(tarball, where):
    where.mkdir(parents=True, exist_ok=True)
    with tarfile.open(tarball) as archive:
        archive.extractall(where, filter="data")
    return next(where.iterdir())


def version_of(binary):
    # Clean minimal environment on purpose: --version must print and exit without
    # a GUI regardless of the caller's session variables.
    env = {"HOME": os.environ.get("HOME", "/tmp"), "PATH": os.environ.get("PATH", "/usr/bin"),
           "QT_QPA_PLATFORM": "offscreen"}
    out = subprocess.run([binary, "--version"], capture_output=True, text=True, timeout=15, env=env)
    assert out.returncode == 0, out.stderr
    return out.stdout.strip()


class Profile:
    def __init__(self, directory, base_env):
        self.directory = directory
        self.env = dict(base_env, NPP_UI_LANGUAGE="russian")
        directory.mkdir(parents=True)
        for var in ("XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_STATE_HOME", "XDG_CACHE_HOME",
                    "XDG_RUNTIME_DIR", "TMPDIR", "HOME"):
            path = directory / var.lower()
            path.mkdir(mode=0o700, exist_ok=True)
            self.env[var] = str(path)
        self.session = Path(self.env["XDG_CONFIG_HOME"]) / "notepad-plus-plus" / "session"
        self.config = Path(self.env["XDG_CONFIG_HOME"]) / "notepad-plus-plus" / "linux-preview.ini"

    def run(self, binary, stage, timeout, *paths, extra_env=None):
        env = dict(self.env, NPP_SESSION_TEST_STAGE=stage)
        if extra_env:
            env.update(extra_env)
        log = (self.directory / f"{stage}.log").open("wb")
        try:
            proc = subprocess.run([binary, *paths], env=env, cwd=self.directory,
                                  stdout=log, stderr=subprocess.STDOUT, timeout=timeout)
        except subprocess.TimeoutExpired:
            tail = (self.directory / f"{stage}.log").read_bytes().decode(errors="replace")[-3000:]
            inventory = []
            try:
                for item in sorted(self.session.iterdir()):
                    inventory.append(f"{item.name} {item.stat().st_size} bytes")
                manifest = self.session / "session.xml"
                if manifest.exists():
                    inventory.append("session.xml references: " +
                                     ", ".join(sorted(set(re.findall(r'backupFilePath="([^"]*)"', manifest.read_text(errors="replace"))))) or "none")
            except FileNotFoundError:
                inventory.append("session directory missing")
            raise RuntimeError(f"{stage}: editor timed out after {timeout}s\n"
                               f"session files: {'; '.join(inventory)}\n--- probe log tail ---\n{tail}")
        finally:
            log.close()
        if proc.returncode:
            tail = (self.directory / f"{stage}.log").read_bytes().decode(errors="replace")[-1500:]
            raise RuntimeError(f"{stage}: editor exited rc={proc.returncode}\n{tail}")

    def backup_with_edit(self):
        """The exact expected draft backup (internal UTF-8 without BOM), durably LINKED
        by the committed session.xml — not merely present as bytes in some neighboring
        file. The store writes backup files before the manifest inside one snapshot,
        and the renames are separated by fsync-heavy atomic writes: a kill synchronized
        on bare bytes can land before the manifest commit, after which recovery
        legitimately restores the previous generation WITHOUT the edit — the contract
        only promises the last edit once the snapshot write completed, i.e. once the
        manifest references the matching backup."""
        want = CONTENT[3:] + b"\r\n" + MARKER
        manifest = self.session / "session.xml"
        try:
            refs = re.findall(r'backupFilePath="([^"]+)"', manifest.read_text(errors="strict"))
        except (FileNotFoundError, UnicodeDecodeError):
            return False
        for ref in refs:
            candidate = self.session / ref
            try:
                if candidate.is_file() and candidate.read_bytes() == want:
                    return True
            except FileNotFoundError:
                continue
        return False


def exercise(root, env):
    old_tarball, new_tarball = PAIR
    for tarball in (old_tarball, new_tarball):
        verify_pair(tarball)
    print(f"upgrade pair: {old_tarball.name} -> {new_tarball.name}", flush=True)

    destdir = root / "dest dir"  # spaces in the target path as well
    target = destdir / PREFIX.lstrip("/")

    # 1. Install the OLDER package, record its version, plant a foreign plugin file.
    install(unpack(old_tarball, root / "unpack-old"), destdir)
    old_binary = (target / "bin/notepad-plus-plus").resolve()
    old_version = version_of(old_binary)
    foreign = target / "lib/notepad-plus-plus/plugins/separate-plugin/personal.txt"
    foreign.parent.mkdir(parents=True, exist_ok=True)
    foreign.write_bytes("мои личные данные плагина\n".encode())

    # 2. Seed run of the OLD build: a user setting through the menu, clean exit.
    p = Profile(root / "profile", env)
    (p.directory / DOCUMENT).write_bytes(CONTENT)
    editor_len = len(CONTENT) - 3
    p.run(old_binary, "upgrade-seed", 60, DOCUMENT,
          extra_env={"NPP_SEED_LEN": str(editor_len)})
    ini = p.config.read_text(encoding="utf-8")
    assert re.search(r"^Zoom=2$", ini, re.M), f"user zoom setting persisted by the old build:\n{ini}"

    # 3. Draft run of the OLD build: unsaved edit, wait for the whole snapshot, SIGKILL.
    env_run = dict(p.env, NPP_SESSION_TEST_STAGE="upgrade-draft", NPP_SEED_LEN=str(editor_len),
                   NPP_DRAFT_MARKER=MARKER.decode())
    log = (p.directory / "upgrade-draft.log").open("wb")
    app = subprocess.Popen([old_binary, DOCUMENT], env=env_run, cwd=p.directory,
                           stdout=log, stderr=subprocess.STDOUT)
    try:
        deadline = time.monotonic() + 90
        while time.monotonic() < deadline:
            if app.poll() is not None:
                raise RuntimeError(f"upgrade-draft: editor exited before the kill, rc={app.returncode}")
            if p.backup_with_edit():
                break
            time.sleep(0.2)
        else:
            raise RuntimeError("upgrade-draft: exact snapshot backup never appeared")
        app.kill()
        assert app.wait(timeout=10) == -signal.SIGKILL
    finally:
        log.close()
        if app.poll() is None:
            app.kill()
            app.wait()
    assert (p.session / "session.xml").exists(), "session manifest written by the old build"
    # The whole profile state as the crash left it: the package reinstall below
    # must not touch it — only the editor binary and resources change.
    manifest_before = {item.name: hashlib.sha256(item.read_bytes()).hexdigest()
                       for item in sorted(p.session.iterdir()) if item.is_file()}

    # 4. Install the NEWER package over the same prefix.
    install(unpack(new_tarball, root / "unpack-new"), destdir)
    new_binary = (target / "bin/notepad-plus-plus").resolve()
    new_version = version_of(new_binary)
    assert new_version != old_version, f"--version must change: {old_version!r} vs {new_version!r}"
    assert "8.9.9.1" in new_version
    print(f"version: {old_version}  ->  {new_version}", flush=True)
    assert foreign.read_bytes() == "мои личные данные плагина\n".encode(), \
        "foreign plugin file intact across the upgrade"
    manifest_after = {item.name: hashlib.sha256(item.read_bytes()).hexdigest()
                      for item in sorted(p.session.iterdir()) if item.is_file()}
    assert manifest_after == manifest_before, \
        f"reinstalling the package must not touch the profile: {manifest_before} vs {manifest_after}"

    # 5. Verify run of the NEW build on the old profile, no file arguments:
    #    the session must reopen the tab with the recovered draft.
    expectation = root / "verify-expectation.bin"
    expectation.write_bytes(CONTENT[3:] + b"\r\n" + MARKER)
    p.run(new_binary, "upgrade-verify", 60,
          extra_env={"NPP_VERIFY_LEN": str(editor_len + len(b"\r\n") + len(MARKER)),
                     "NPP_EXPECT_ZOOM": "2",
                     "NPP_EXPECT_EDITOR": str(expectation)})
    print("PASS upgrade: same-prefix install changes --version; user setting, document, "
          "session state and the old build's crash-draft exact in the new build; "
          "foreign plugin file intact", flush=True)


PAIR = None


def main():
    global PAIR
    PAIR = prepare_pair()
    scratch = work / "upgrade-check"
    scratch.mkdir(parents=True, exist_ok=True)
    sessions.main(exercise, PROBE_SOURCE, scratch)
    print("PASS upgrade path: reinstall-into-the-same-prefix verified on two real packages", flush=True)


if __name__ == "__main__":
    main()
