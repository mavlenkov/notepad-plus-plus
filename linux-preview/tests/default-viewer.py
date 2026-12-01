"""Exercise real MIME associations in a private XDG profile without opening a desktop."""

import json
import os
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory
import time


PREVIEW = Path(__file__).resolve().parents[1]


def run_suite(directory):
    binary = directory / "сборка с пробелом" / "viewer probe"
    binary.parent.mkdir()
    build_env = dict(os.environ, TMPDIR=str(directory))
    local_pc = PREVIEW / "work/pkgconfig"
    if local_pc.is_dir():
        build_env["PKG_CONFIG_PATH"] = os.pathsep.join(filter(None, (
            build_env.get("PKG_CONFIG_PATH"), str(local_pc))))
    flags = directory / "compiler.flags"
    flags.write_bytes(subprocess.check_output(
        ["pkg-config", "--cflags", "--libs", "Qt6Gui", "gio-2.0"], env=build_env))
    subprocess.run([os.environ.get("CXX", "c++"), "-std=c++17", "-fPIC", "-Wall", "-Wextra",
                    Path(__file__).with_suffix(".cpp"), "@" + str(flags), "-o", binary],
                   env=build_env, check=True)

    bins, apps = directory / "bin", directory / "data/applications"
    config, system = directory / "config", directory / "system"
    for folder in (bins, apps, config, system, directory / "home", directory / "cache", directory / "runtime"):
        folder.mkdir(mode=0o700, parents=True)
    # Reuse the shared MIME database without inheriting any installed .desktop entries.
    (system / "mime").symlink_to("/usr/share/mime", target_is_directory=True)
    env = {key: value for key, value in os.environ.items()
           if not key.startswith(("XDG_", "GIO_", "NPP_", "QT_", "DBUS_", "WAYLAND_", "LD_PRELOAD"))
           and key != "DISPLAY"}
    recorded, self_log = directory / "received", directory / "self"
    env.update(PATH=str(bins) + os.pathsep + os.defpath, HOME=str(directory / "home"),
               TMPDIR=str(directory), XDG_CONFIG_HOME=str(config), XDG_CONFIG_DIRS=str(system),
               XDG_DATA_HOME=str(apps.parent), XDG_DATA_DIRS=str(system), XDG_CACHE_HOME=str(directory / "cache"),
               XDG_RUNTIME_DIR=str(directory / "runtime"), DBUS_SESSION_BUS_ADDRESS="disabled:",
               QT_QPA_PLATFORM="offscreen", GIO_USE_VFS="local", NPP_TEST_RECEIVED=str(recorded),
               NPP_TEST_SELF_LOG=str(self_log), LC_ALL="C.UTF-8")

    def executable(name, body):
        path = bins / name
        path.write_text(body)
        path.chmod(0o700)
        return path

    viewer = executable("npp-record-document",
                        '#!/usr/bin/python3\nimport json, os, sys\nfrom pathlib import Path\n'
                        'log = Path(os.environ["NPP_TEST_RECEIVED"])\n'
                        'with log.with_suffix(".tmp").open("w") as handle:\n'
                        '    json.dump([sys.argv[1:], Path(sys.argv[1]).read_bytes().hex()], handle)\n'
                        'log.with_suffix(".tmp").replace(log)\n')
    self_alias = bins / "npp-self-alias"
    os.link(binary, self_alias)
    percent = bins / "self%viewer"
    os.link(binary, percent)
    # GIO validates the unexpanded Exec when loading the entry, then expands %% at launch.
    escaped = bins / "self%%viewer"
    escaped.symlink_to(viewer)
    launcher_alias = bins / "npp-launcher-alias"
    launcher_alias.symlink_to(viewer)
    handlers = {"record": viewer.name, "broken": viewer.name, "self": self_alias.name,
                "quoted": f'"{binary}"', "percent": escaped.name}
    for name, program in handlers.items():
        workdir = f"Path={directory / 'missing-working-directory'}\n" if name == "broken" else ""
        (apps / (name + ".desktop")).write_text(
            f"[Desktop Entry]\nType=Application\nName={name}\nExec={program} %f\n{workdir}"
            "Terminal=false\nMimeType=text/plain;application/x-shellscript;")
    subprocess.run(["update-desktop-database", apps], env=env, check=True)

    def default(name):
        (config / "mimeapps.list").write_text(
            f"[Default Applications]\ntext/plain={name}.desktop;\napplication/x-shellscript={name}.desktop;\n")

    def run(command, path, **overrides):
        return json.loads(subprocess.check_output([binary, command, path], env={**env, **overrides}, timeout=8))

    def expect_error(result, *, available=False):
        assert result["available"] is available and result["success"] is False, result
        assert result["message"] and isinstance(result["code"], int), result

    def read_when_ready(path):
        deadline = time.monotonic() + 5
        while not path.exists() and time.monotonic() < deadline:
            time.sleep(0.02)
        return path.read_bytes()

    source_dir = directory / "папка #1"
    source_dir.mkdir()
    source = source_dir / 'отчёт $HOME; & " %20.txt'
    source.write_bytes("Кириллица\r\n".encode())
    source_link = directory / "ссылка.txt"
    source_link.symlink_to(source)
    default("record")
    assert run("query", source) == {"available": True} and not recorded.exists()
    for entry, mode in ((source, "document"), (source_link, "workspace")):
        assert run(mode, entry) == {"available": True, "success": True}
        assert json.loads(read_when_ready(recorded)) == [[str(entry)], source.read_bytes().hex()]
        recorded.unlink()
    print("PASS external handler receives a single literal path and original bytes for both sources")

    attempted = directory / "executed"
    script = source_dir / "обычный документ.sh"
    script.write_text('#!/bin/sh\nprintf ran > "$NPP_TEST_EXECUTED"\n')
    script.chmod(0o700)
    assert run("document", script, NPP_TEST_EXECUTED=str(attempted)) == {"available": True, "success": True}
    assert json.loads(read_when_ready(recorded)) == [[str(script)], script.read_bytes().hex()]
    recorded.unlink()
    assert not attempted.exists()
    print("PASS an executable document opens in its associated reader")

    for handler in ("self", "quoted", "percent"):
        default(handler)
        expect_error(run("document", source))
        assert not self_log.exists()
        assert run("workspace", source) == {"available": False, "success": True}
        assert read_when_ready(self_log) == os.fsencode(source)
        self_log.unlink()

    default("record")
    expect_error(run("document", source, NPP_PREVIEW_LAUNCHER=str(launcher_alias)))
    expect_error(run("document", source, NPP_TEST_DESKTOP_ID="record"))
    launched = {"GIO_LAUNCHED_DESKTOP_FILE": str(apps / "record.desktop")}
    expect_error(run("document", source, NPP_TEST_MATCH_PID="1", **launched))
    assert run("query", source, GIO_LAUNCHED_DESKTOP_FILE_PID="0", **launched) == {"available": True}
    assert not recorded.exists()
    print("PASS own binary, launcher and desktop identity, inherited PID and workspace self-open")

    missing = directory / "missing.txt"
    fifo = directory / "pipe"
    os.mkfifo(fifo)
    dangling = directory / "dangling-link"
    dangling.symlink_to(missing)
    for entry in (missing, directory, fifo, dangling, "relative.txt"):
        expect_error(run("document", entry))
    expect_error(run("null-path", source))
    unassociated = directory / "unassociated.pdf"
    unassociated.write_bytes(b"%PDF-1.4\n")
    expect_error(run("document", unassociated))
    expect_error(run("workspace", unassociated))
    deleted = directory / "just-deleted.txt"
    deleted.write_text("a\n")
    expect_error(run("removed", deleted), available=True)
    default("broken")
    expect_error(run("document", source), available=True)
    assert not recorded.exists()
    print("PASS invalid, unassociated and disappeared files, FIFO and native launch failure")


if __name__ == "__main__":
    work = PREVIEW / "work/default-viewer-check"
    work.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(prefix="component-", dir=work) as tmp:
        run_suite(Path(tmp))
