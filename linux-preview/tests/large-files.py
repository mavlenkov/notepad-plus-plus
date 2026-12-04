"""Large documents and write-failure scenarios on the installed binary.

X11 (private Xvfb through the sessions harness) and headless KWin Wayland:
  * large-edit/large-reopen — reproducible ~48 MiB UTF-8 with BOM, Cyrillic and
    CRLF: open, edit at the start and the end, Ctrl+S, reopen; the driver
    verifies the exact bytes and sha256 independently of the editor;
  * save-fail — controlled ENOSPC injected mid-write of the temporary output
    file (LD_PRELOAD interposition in the probe, no real disk pressure):
    the error dialog must actually appear (the probe requires it before the
    retry), original bytes exactly intact, exact dirty editor content,
    successful retry verified byte for byte against independent fixtures;
  * saveas-fail — the same for Save As: no partial output file, the tab keeps
    its original binding, successful retry rebinds to the copy;
  * large-crash/large-recovered — unsaved edit of the large file backed up by
    the periodic snapshot is recovered after SIGKILL.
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
from xml.etree import ElementTree

preview = Path(__file__).resolve().parents[1]
work = preview / "work"
sys.path.insert(0, str(preview / "tests"))
import sessions
import packaging
import private_desktop

BIG = "большой.txt"
MEDIUM = "сбой.txt"
SOURCE = "источник.txt"
COPY = "копия.txt"


def big_content(target_size):
    """Reproducible UTF-8 content with BOM, Cyrillic and CRLF."""
    line = "строка {:07d}: Проверка кириллицы ABCDEFGHIJKLMNOPQRSTUVWXYZ повторение содержимого строки\r\n"
    out = bytearray()
    index = 0
    while len(out) < target_size:
        out += line.format(index).encode("utf-8")
        index += 1
    return b"\xef\xbb\xbf" + bytes(out)


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def editor_length(data):
    """Scintilla length in bytes: decoded UTF-8 document without the BOM."""
    assert data.startswith(b"\xef\xbb\xbf")
    return len(data) - 3


def run(binary, profile_dir, stage, *args, extra_env=None, timeout=180):
    # The editor inherits ONLY the fully prepared profile dictionary: the
    # scrubbed harness env, the private bus/display of this run and the
    # per-profile XDG homes. Starting from os.environ would re-attach every
    # excluded pointer of the invoking session (XAUTHORITY, DISPLAY,
    # WAYLAND_DISPLAY, DBUS_STARTER_*, SESSION_MANAGER) wherever the
    # prepared dict does not override the key — proven in a clean clone.
    env = dict(profile_dir.env)
    env["NPP_SESSION_TEST_STAGE"] = stage
    if extra_env:
        env.update(extra_env)
    log = profile_dir.directory / f"{stage}.log"
    with log.open("wb") as out:
        proc = subprocess.run([binary, *args], cwd=profile_dir.directory, env=env,
                              stdout=out, stderr=subprocess.STDOUT, timeout=timeout)
    if proc.returncode:
        tail = log.read_bytes().decode(errors="replace")[-2000:]
        raise RuntimeError(f"{stage}: editor exited rc={proc.returncode}\n{tail}")
    return log.read_bytes().decode(errors="replace")


def require_exact(actual, expected, what):
    """Full byte comparison with a first-divergence report; no length/suffix shortcuts."""
    if actual == expected:
        return
    common = 0
    for a, b in zip(actual, expected):
        if a != b:
            break
        common += 1
    raise AssertionError(f"{what}: diverge at byte {common} "
                         f"(len {len(actual)} vs {len(expected)}, sha256 {sha256(actual)} vs {sha256(expected)})")


def write_expectations(root, label, stage, **blobs):
    """Independent Python-computed fixtures the probe compares against, byte for byte."""
    directory = root / f"{label}-{stage}-expect"
    directory.mkdir(parents=True, exist_ok=True)
    env = {}
    for key, data in blobs.items():
        path = directory / key
        path.write_bytes(data)
        env[f"NPP_EXPECT_{key.upper().replace('-', '_')}"] = str(path)
    return env


def negative_control():
    """The exactness comparisons must catch a single corrupted byte in the middle."""
    base = bytearray(big_content(128 * 1024))
    for middle in (len(base) // 2, len(base) // 3):
        corrupted = bytes(base[:middle] + bytes([base[middle] ^ 0xFF]) + base[middle + 1:])
        try:
            require_exact(corrupted, bytes(base), "negative control")
        except AssertionError:
            continue
        raise RuntimeError("negative control: middle-byte corruption went undetected")
    print("PASS negative control: middle-byte corruption detected by the exact comparison", flush=True)


class Profile:
    def __init__(self, directory, base_env):
        self.directory = directory
        self.env = dict(base_env, NPP_UI_LANGUAGE="russian")
        directory.mkdir(parents=True)
        for var in ("XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_STATE_HOME", "XDG_CACHE_HOME",
                    "XDG_RUNTIME_DIR", "TMPDIR", "HOME"):
            if var == "XDG_RUNTIME_DIR" and var in base_env:
                continue  # Wayland: the compositor socket lives in the shared runtime dir
            path = directory / var.lower()
            path.mkdir(mode=0o700, exist_ok=True)
            self.env[var] = str(path)
        self.session = Path(self.env["XDG_CONFIG_HOME"]) / "notepad-plus-plus" / "session"


def cut_lines(data, limit):
    # valid UTF-8 fixture slice: end at the last CRLF at or before the limit
    end = data.rfind(b"\r\n", 0, limit)
    assert end > 0, "fixture has no CRLF before the limit"
    return data[:end + 2]


def fault_env(profile_dir, basename, after):
    return {"NPP_FAULT_DIR": str(profile_dir.directory) + "/", "NPP_FAULT_BASE": basename,
            "NPP_FAULT_AFTER": str(after)}


def scenarios(root, env, binary, big, label):
    negative_control()
    big_len = editor_length(big)
    start_mark = b"START-MARK\r\n"
    end_mark = b"\r\nEND-MARK"
    edited_big = big[:3] + start_mark + big[3:] + end_mark
    edited_len = big_len + len(start_mark) + len(end_mark)

    # 1. open large, edit start+end, save; verified externally by exact bytes and hash
    p = Profile(root / f"{label}-large-edit", env)
    shutil_bytes = (p.directory / BIG)
    shutil_bytes.write_bytes(big)
    run(binary, p, "large-edit", "-nosession", BIG,
        extra_env={"NPP_LARGE_LEN": str(big_len)})
    on_disk = (p.directory / BIG).read_bytes()
    assert on_disk == edited_big, f"large-edit: disk bytes diverge, size {len(on_disk)} vs {len(edited_big)}"
    print(f"PASS {label} large-edit: {len(big)} bytes opened/edited/saved, sha256={sha256(on_disk)}", flush=True)

    # 2. reopen the saved large file
    p = Profile(root / f"{label}-large-reopen", env)
    (p.directory / BIG).write_bytes(edited_big)
    run(binary, p, "large-reopen", "-nosession", BIG,
        extra_env={"NPP_LARGE_LEN2": str(edited_len),
                   **write_expectations(root, label, "large-reopen",
                                        editor=start_mark + big[3:] + end_mark)})
    assert sha256((p.directory / BIG).read_bytes()) == sha256(edited_big)
    print(f"PASS {label} large-reopen: reload verified in-editor and by hash", flush=True)

    # 3. controlled write failure on save of an existing document
    medium = cut_lines(big, 8 * 1024 * 1024)
    p = Profile(root / f"{label}-save-fail", env)
    (p.directory / MEDIUM).write_bytes(medium)
    retry_mark = b"\r\nRETRY-MARK"
    run(binary, p, "save-fail", "-nosession", MEDIUM,
        extra_env={"NPP_MEDIUM_LEN": str(editor_length(medium)),
                   **fault_env(p, MEDIUM, 256 * 1024),
                   **write_expectations(root, label, "save-fail",
                                        editor=medium[3:] + retry_mark,
                                        disk_original=medium,
                                        disk_final=medium + retry_mark)})
    final = (p.directory / MEDIUM).read_bytes()
    require_exact(final, medium + retry_mark, "save-fail final bytes")
    print(f"PASS {label} save-fail: mid-write ENOSPC, error dialog, disk intact, edit retained, retry saved", flush=True)

    # 4. controlled write failure on Save As
    source = cut_lines(big, 2 * 1024 * 1024)
    p = Profile(root / f"{label}-saveas-fail", env)
    (p.directory / SOURCE).write_bytes(source)
    copy_mark = b"\r\nCOPY-MARK"
    run(binary, p, "saveas-fail", "-nosession", SOURCE,
        extra_env={**fault_env(p, COPY, 256 * 1024),
                   **write_expectations(root, label, "saveas-fail",
                                        editor=source[3:] + copy_mark,
                                        disk_original=source,
                                        disk_final=source + copy_mark)})
    copy_bytes = (p.directory / COPY).read_bytes()
    require_exact(copy_bytes, source + copy_mark, "save-as copy bytes")
    require_exact((p.directory / SOURCE).read_bytes(), source, "save-as source bytes")
    print(f"PASS {label} saveas-fail: no partial output, binding kept, retry exact", flush=True)

    # 5. crash recovery of an unsaved large-file edit after the periodic snapshot
    crash_editor = big[3:] + b"\r\nCRASH-MARK"
    p = Profile(root / f"{label}-large-crash", env)
    (p.directory / BIG).write_bytes(big)
    env_run = dict(p.env)
    env_run["NPP_SESSION_TEST_STAGE"] = "large-crash"
    env_run["NPP_LARGE_LEN"] = str(big_len)
    log = (p.directory / "large-crash.log").open("wb")
    app = subprocess.Popen([binary, BIG], cwd=p.directory, env=env_run, stdout=log, stderr=subprocess.STDOUT)
    try:
        deadline = time.monotonic() + 120
        backed_up = False
        while time.monotonic() < deadline:
            if app.poll() is not None:
                raise RuntimeError(f"large-crash: editor exited before the kill, rc={app.returncode}")
            try:
                manifest = ElementTree.parse(p.session / "session.xml")
                for entry in manifest.findall("./Session/mainView/File"):
                    name = entry.get("backupFilePath")
                    if entry.get("filename") == str(p.directory / BIG) and name and Path(name).name == name:
                        backup = (p.session / name).read_bytes()
                        if backup == crash_editor:
                            backed_up = True
            except (FileNotFoundError, ElementTree.ParseError):
                pass
            if backed_up:
                break
            time.sleep(0.2)
        assert backed_up, "large-crash: snapshot backup with the edit never appeared"
        app.kill()
        assert app.wait(timeout=10) == -signal.SIGKILL
    finally:
        log.close()
        if app.poll() is None:
            app.kill()
            app.wait()
    run(binary, p, "large-recovered", BIG,
        extra_env={"NPP_LARGE_LEN3": str(big_len + len(b"\r\nCRASH-MARK")),
                   **write_expectations(root, label, "large-recovered", editor=crash_editor)})
    require_exact((p.directory / BIG).read_bytes(), big, "original file untouched before an explicit save")
    print(f"PASS {label} large-crash/recovered: whole snapshot, SIGKILL, byte-exact recovery, original intact", flush=True)



def profile_control(root, env, binary, small, label):
    """The focused isolation regression: only the two editor branches the
    environment inheritance was proven leaky in — one normal run and the
    crash-draft pair — on a small fixture. The byte mechanics are identical
    to the full scenarios; what is under test here is WHICH environment the
    child editor carries, and the harness outside scans /proc for it."""
    small_len = editor_length(small)
    p = Profile(root / f"{label}-large-edit", env)
    (p.directory / BIG).write_bytes(small)
    run(binary, p, "large-edit", "-nosession", BIG,
        extra_env={"NPP_LARGE_LEN": str(small_len)})
    print(f"PASS {label} profile-control large-edit: normal branch on the prepared env only", flush=True)

    crash_editor = small[3:] + b"\r\nCRASH-MARK"
    p = Profile(root / f"{label}-large-crash", env)
    (p.directory / BIG).write_bytes(small)
    env_run = dict(p.env)
    env_run["NPP_SESSION_TEST_STAGE"] = "large-crash"
    env_run["NPP_LARGE_LEN"] = str(small_len)
    log = (p.directory / "large-crash.log").open("wb")
    app = subprocess.Popen([binary, BIG], cwd=p.directory, env=env_run, stdout=log, stderr=subprocess.STDOUT)
    try:
        # Hold the editor alive a little past the snapshot, so the harness
        # outside can read its /proc environ in the running state.
        deadline = time.monotonic() + 120
        backed_up = False
        while time.monotonic() < deadline:
            if app.poll() is not None:
                raise RuntimeError(f"profile-control large-crash: editor exited early rc={app.returncode}")
            try:
                manifest = ElementTree.parse(p.session / "session.xml")
                for entry in manifest.findall("./Session/mainView/File"):
                    name = entry.get("backupFilePath")
                    if entry.get("filename") == str(p.directory / BIG) and name and Path(name).name == name:
                        if (p.session / name).read_bytes() == crash_editor:
                            backed_up = True
            except (FileNotFoundError, ElementTree.ParseError):
                pass
            if backed_up:
                break
            time.sleep(0.2)
        assert backed_up, "profile-control large-crash: snapshot never appeared"
        time.sleep(2)
        app.kill()
        assert app.wait(timeout=10) == -signal.SIGKILL
    finally:
        log.close()
        if app.poll() is None:
            app.kill()
            app.wait()
    run(binary, p, "large-recovered", BIG,
        extra_env={"NPP_LARGE_LEN3": str(small_len + len(b"\r\nCRASH-MARK")),
                   **write_expectations(root, label, "large-recovered", editor=crash_editor)})
    print(f"PASS {label} profile-control large-crash/recovered: crash-draft branch on the prepared env only", flush=True)


def x11_control_exercise(binary, small):
    def exercise(root, env):
        compile_injector(root / "libwritefault.so")
        env = dict(env, LD_PRELOAD="libsession-probe.so libwritefault.so")
        profile_control(root, env, str(binary), small, "x11")
    return exercise


def negative_probe_control(root, env, binary, big, label):
    """The in-probe comparisons must catch a single corrupted byte in the middle
    of the independent editor fixture: the save-fail scenario has to die."""
    medium = cut_lines(big, 8 * 1024 * 1024)
    retry_mark = b"\r\nRETRY-MARK"
    editor = bytearray(medium[3:] + retry_mark)
    middle = len(editor) // 2
    editor[middle] ^= 0xFF
    p = Profile(root / f"{label}-save-fail-negative", env)
    (p.directory / MEDIUM).write_bytes(medium)
    try:
        run(binary, p, "save-fail", "-nosession", MEDIUM,
            extra_env={"NPP_MEDIUM_LEN": str(editor_length(medium)),
                       **fault_env(p, MEDIUM, 256 * 1024),
                       **write_expectations(root, label, "save-fail-negative",
                                            editor=bytes(editor),
                                            disk_original=medium,
                                            disk_final=medium + retry_mark)})
    except RuntimeError as failure:
        assert "exact unsaved content" in str(failure),             f"negative probe control: unexpected failure mode: {str(failure)[-300:]}"
        print("PASS negative probe control: middle-byte fixture corruption fails the scenario "
              "inside the probe", flush=True)
        return
    raise RuntimeError("negative probe control: middle-byte corruption went undetected by the probe")


def compile_injector(out_path):
    subprocess.run(["c++", "-std=c++17", "-fPIC", "-shared", "-Wall",
                    str(preview / "tests/write-fault.cpp"), "-o", str(out_path)], check=True)


def x11_exercise(binary, big):
    def exercise(root, env):
        compile_injector(root / "libwritefault.so")
        env = dict(env, LD_PRELOAD="libsession-probe.so libwritefault.so")
        scenarios(root, env, str(binary), big, "x11")
        negative_probe_control(root, env, str(binary), big, "x11")
    return exercise


def wayland(root, env, binary, big):
    # The compositor environment is initialized through the common contract:
    # scrubbed of every inherited session pointer, private HOME and all XDG
    # directories, private runtime — and one real private bus without service
    # directories, because KWin talks to D-Bus and a dummy address would
    # leave it probing the user session.
    (root / "wl-desktop").mkdir(exist_ok=True)
    base, runtime, bus = private_desktop.prepare(root / "wl-desktop", base=env)
    base.update(XDG_SESSION_TYPE="wayland", LIBGL_ALWAYS_SOFTWARE="1", QT_QUICK_BACKEND="software",
                KWIN_COMPOSE="Q", GALLIUM_DRIVER="llvmpipe", NO_AT_BRIDGE="1")
    base.pop("LD_PRELOAD", None)
    base.pop("LD_LIBRARY_PATH", None)
    base.pop("DISPLAY", None)
    base.pop("QT_QPA_PLATFORM", None)
    socket = private_desktop.unique_socket_name("npp-large-wl")
    probe_path = env["LD_LIBRARY_PATH"]
    probe_name = env["LD_PRELOAD"]
    with open(root / "kwin.log", "wb") as log:
        wm = private_desktop.spawn(["kwin_wayland", "--virtual", "--width", "1280", "--height", "800",
                               "--no-lockscreen", "--no-global-shortcuts", "--no-kactivities",
                               "--socket", socket], env=base, stdout=log, stderr=subprocess.STDOUT)
        try:
            deadline = time.monotonic() + 10
            while not (runtime / socket).is_socket():
                if time.monotonic() > deadline or wm.poll() is not None:
                    raise RuntimeError("private KWin Wayland compositor startup failed")
                time.sleep(.05)
            wl = dict(base, WAYLAND_DISPLAY=socket, QT_QPA_PLATFORM="wayland",
                      LD_PRELOAD=probe_name, LD_LIBRARY_PATH=probe_path)
            scenarios(root, wl, str(binary), big, "wayland")
        finally:
            wm.terminate()
            try:
                wm.wait(4)
            except subprocess.TimeoutExpired:
                wm.kill()
                wm.wait()
            private_desktop.stop(bus)
            shutil.rmtree(runtime, ignore_errors=True)
    print("PASS wayland: same large-file scenarios through the installed binary", flush=True)


def control_main():
    """Focused regression entry (--profile-control): real installed editor,
    real private X11, small fixture, only the two branches the inherited
    environment leak lived in. NOT a replacement for the full 48 MiB suite."""
    small = big_content(1024 * 1024)
    scratch = work / "large-files-control"
    scratch.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="large-control-", dir=scratch) as temp:
        root = Path(temp)
        tarball = packaging.build_package()
        _, binary, _ = packaging.install_isolated(tarball, root / "install-root")
        sessions.main(x11_control_exercise(binary, small), preview / "tests/large-files.cpp",
                      scratch, binary=binary)
    print("PASS large-files profile-control: both formerly leaky branches verified", flush=True)


def main():
    big = big_content(48 * 1024 * 1024)
    print(f"large fixture: {len(big)} bytes, sha256={sha256(big)}", flush=True)
    scratch = work / "large-files-check"
    scratch.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="large-", dir=scratch) as temp:
        root = Path(temp)
        tarball = packaging.build_package()
        _, binary, _ = packaging.install_isolated(tarball, root / "install-root")
        sessions.main(x11_exercise(binary, big), preview / "tests/large-files.cpp",
                      scratch, binary=binary)
        # Wayland round inside the same scratch but outside the X11 harness.
        with tempfile.TemporaryDirectory(prefix="large-wl-", dir=scratch) as temp_wl:
            wl_root = Path(temp_wl)
            env = private_desktop.scrubbed_env()
            env["LD_PRELOAD"] = "libsession-probe.so"
            # The probe lives in the sessions scratch temp dir, which is already gone;
            # compile our own copy here for the compositor round.
            probe = wl_root / "libsession-probe.so"
            scintilla = preview.parent / "scintilla"
            subprocess.run(["c++", "-std=c++17", "-fPIC", "-shared", "-Wall", "-Wextra", "-DSCINTILLA_QT=1",
                            "-I" + str(scintilla / "qt/ScintillaEditBase"), "-I" + str(scintilla / "include"),
                            "-I" + str(scintilla / "src"), "-I" + str(preview.parent / "PowerEditor/src"),
                            str(preview / "tests/large-files.cpp"), "@" + str(work / "qt-widgets.flags"),
                            "-o", str(probe)], check=True)
            compile_injector(wl_root / "libwritefault.so")
            env["LD_PRELOAD"] = probe.name + " libwritefault.so"
            env["LD_LIBRARY_PATH"] = str(wl_root)
            wayland(wl_root, env, binary, big)
    print("PASS large-files: all scenarios on the installed binary under X11 and KWin Wayland", flush=True)


if __name__ == "__main__":
    if len(sys.argv) > 1 and sys.argv[1] == "--profile-control":
        control_main()
        sys.exit(0)
    main()
