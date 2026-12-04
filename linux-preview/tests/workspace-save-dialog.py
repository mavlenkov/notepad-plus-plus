"""Regression test: exactly one overwrite confirmation for the final workspace path.

Drives ProjectPanel::saveWorkspaceAs through the real native KDE KFileWidget and through
the standard Qt file dialog with QTest user input on an isolated display and profile.
"""

import os
from pathlib import Path
import select
import shutil
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
import private_desktop

sys.dont_write_bytecode = True

preview = Path(__file__).resolve().parents[1]
work = preview / "work"

SCENARIOS = {
    # scenario: (own, native, errors, saved, preserved, valid, created, createdvalid, extensionless)
    "noext-cancel":        (1, 0, 0, 0, 1, 0, 0, 0, 0),
    "noext-overwrite":     (1, 0, 0, 1, 0, 1, 0, 0, 0),
    "explicit-overwrite":  (1, 0, 0, 1, 0, 1, 0, 0, 0),
    "newname":             (0, 0, 0, 1, 0, 0, 1, 1, 0),
    "readonly-target":     (1, 0, 1, 0, 1, 0, 0, 0, 0),
}
KEYS = ("own", "native", "errors", "saved", "preserved", "valid", "created", "createdvalid", "extensionless")
CAPTIONS = {"english": ("Overwrite", "Cancel"), "russian": ("Перезаписать", "Отмена")}


def kde_theme_available():
    for pattern in ("/usr/lib*/qt6/plugins/platformthemes/KDEPlasmaPlatformTheme*.so",
                    "/usr/lib/*/qt6/plugins/platformthemes/KDEPlasmaPlatformTheme*.so"):
        if list(Path("/").glob(pattern.lstrip("/"))):
            return True
    return False


def compile_probe(root, env):
    probe = root / "workspace-save-probe"
    scintilla = preview.parent / "scintilla"
    subprocess.run(["c++", "-std=c++17", "-fPIC", "-Wall", "-Wextra",
                    "-I" + str(preview), "-I" + str(scintilla / "qt/ScintillaEditBase"),
                    "-I" + str(scintilla / "include"), "-I" + str(scintilla / "src"),
                    "-I" + str(preview.parent / "PowerEditor/src"),
                    str(preview / "tests/workspace-save-dialog.cpp"),
                    "@" + str(work / "qt-widgets.flags"),
                    "-I/usr/include/qt6/QtTest", "-lQt6Test",
                    "-o", probe], env=env, check=True)
    return probe


def isolated_env(root, base, display, mode, language):
    env = dict(base)
    for var, sub in (("HOME", "home"), ("XDG_CONFIG_HOME", "config"), ("XDG_CACHE_HOME", "cache"),
                     ("XDG_STATE_HOME", "state"), ("XDG_DATA_HOME", "data")):
        path = root / sub
        path.mkdir(mode=0o700, exist_ok=True)
        env[var] = str(path)
    for sub in ("runtime", "tmp"):
        (root / sub).mkdir(mode=0o700, exist_ok=True)
    env["XDG_RUNTIME_DIR"] = f"/proc/{os.getpid()}/cwd/runtime"
    env["TMPDIR"] = f"/proc/{os.getpid()}/cwd/tmp"
    env.update(DISPLAY=display, QT_QPA_PLATFORM="xcb", LC_ALL="C.UTF-8", LANGUAGE="en_US",
               GVFS_DISABLE_FUSE="1", NO_AT_BRIDGE="1", NPP_UI_LANGUAGE=language,
               NPP_UI_CATALOGS=str(work / "ui-languages.rcc"))
    for var in ("WAYLAND_DISPLAY", "SESSION_MANAGER", "GTK_USE_PORTAL", "QT_USE_PORTAL"):
        env.pop(var, None)
    if mode == "kde":
        env.update(QT_QPA_PLATFORMTHEME="kde", XDG_CURRENT_DESKTOP="KDE")
        env.pop("DBUS_SESSION_BUS_ADDRESS", None)
    else:
        env.update(QT_QPA_PLATFORMTHEME="generic", XDG_CURRENT_DESKTOP="generic")
        env["DBUS_SESSION_BUS_ADDRESS"] = "unix:path=" + str(root / "no-bus")
    return env


def run_mode(mode, language, probe, root, base_env):
    mode_root = root / f"{mode}-{language}"
    mode_root.mkdir()
    shutil.copy2(probe, mode_root / probe.name)
    results = {}
    bus = None
    server, display = None, None
    sockdir = None
    try:
        log = open(mode_root / "xvfb.log", "w+b")
        server, display = private_desktop.start_xvfb(dict(base_env), log)
        log.close()
        env = isolated_env(mode_root, base_env, display, mode, language)
        if mode == "kde":
            # A private bus owned by this harness — never dbus-run-session,
            # whose PATH name inside the desktop boundary is the validating
            # wrapper. The real KDE platformtheme only needs the address,
            # and a bus without service directories activates nothing.
            import tempfile
            sockdir = Path(tempfile.mkdtemp(prefix="npdbus-", dir="/tmp"))
            bus, bus_address = private_desktop.start_bus(env, mode_root, runtime=sockdir)
            env["DBUS_SESSION_BUS_ADDRESS"] = bus_address
        previous = os.getcwd()
        os.chdir(mode_root)
        command = [str(mode_root / probe.name)]
        timed_out = False
        with (mode_root / "probe.log").open("w+b") as log:
            try:
                subprocess.run(command, cwd=mode_root, env=env, timeout=240,
                               stdout=log, stderr=subprocess.STDOUT)
            except subprocess.TimeoutExpired:
                timed_out = True
            finally:
                os.chdir(previous)
        output = (mode_root / "probe.log").read_bytes().decode(errors="replace")
        (work / f"workspace-save-{mode}-{language}.log").write_text(output, encoding="utf-8")
        assert not timed_out, f"probe timed out in {mode}: {output[-1500:]}"
        for line in output.splitlines():
            if line.startswith("shell=") and mode == "kde":
                assert "KDEPlatformFileDialog" in line, f"not a native KDE dialog: {line}"
            if line.startswith("shell=") and mode == "qt":
                assert "QFileDialog" in line, f"not the standard Qt dialog: {line}"
            if line.startswith("confirm-own buttons="):
                shown = line.split("text=", 1)[0][len("confirm-own buttons="):].strip().split("|")
                overwrite, cancel = CAPTIONS[language]
                assert overwrite in shown and cancel in shown, \
                    f"{mode}/{language}: confirmation shows {shown}, expected {overwrite}/{cancel}"
                assert len(shown) == 2, f"{mode}/{language}: unexpected confirmation buttons {shown}"
            if line.startswith("RESULT "):
                fields = dict(item.split("=", 1) for item in line.split()[1:])
                name = fields.pop("scenario")
                results[name] = {key: int(value) for key, value in fields.items()}
    finally:
        if bus is not None:
            private_desktop.stop(bus)
        if sockdir is not None:
            private_desktop.release(sockdir)
        private_desktop.stop(server)
        subprocess.run(["fusermount3", "-u", str(mode_root / "runtime/doc")],
                       check=False, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    assert "ALL-DONE" in output, f"probe did not finish in {mode}: {output[-1500:]}"
    return results


def check_results(mode, results):
    assert set(results) == set(SCENARIOS), (mode, sorted(results))
    for scenario, expected in SCENARIOS.items():
        actual = results[scenario]
        wanted = dict(zip(KEYS, expected))
        assert actual == wanted, f"{mode}/{scenario}: {actual} != {wanted}"


def exercise():
    subprocess.run([preview / "run.sh", "--build-only"], check=True)
    with tempfile.TemporaryDirectory(prefix="workspace-save-", dir=work, ignore_cleanup_errors=True) as temp:
        root = Path(temp)
        # One prepared harness environment before the first Xvfb exists:
        # scrubbed session pointers, private HOME/XDG/runtime, one real
        # private bus. The X server, the compositor-facing KDE theme and the
        # probes all descend from it — nothing inherits the user session.
        env, runtime, harness_bus = private_desktop.prepare(root)
        probe = compile_probe(root, env)
        try:
            for mode in ("kde", "qt"):
                if mode == "kde" and not kde_theme_available():
                    print("SKIP kde: KDEPlasmaPlatformTheme plugin is not installed", flush=True)
                    continue
                for language in ("english", "russian"):
                    results = run_mode(mode, language, probe, root, env)
                    check_results(mode, results)
                    print(f"PASS {mode}/{language}: exactly one confirmation with explicit Overwrite/Cancel captions "
                          "for the final path, Cancel preserves bytes, Overwrite writes valid XML", flush=True)
        finally:
            private_desktop.stop(harness_bus)
            shutil.rmtree(runtime, ignore_errors=True)


if __name__ == "__main__":
    exercise()
