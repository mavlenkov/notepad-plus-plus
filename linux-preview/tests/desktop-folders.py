"""Test folder and terminal commands on a private bus and X11 display."""

import os
from pathlib import Path
import select
import shutil
import subprocess
import sys
from uuid import uuid4
from xml.etree import ElementTree as ET

sys.dont_write_bytecode = True
from sessions import Profile, main

FOLDER = "Папка #1 100%"
FILE = "отчёт #2 %20.txt"
LEFT = "слева.txt"
RIGHT = "справа.txt"
BODY = "Исходный текст\n".encode()


def check_kde_terminals(profile, named, terminal, logfile):
    # Only the test launchers and the optional real KDE config reader are in PATH.
    bin_dir = terminal.parent
    terminal.unlink()
    recorder = '#!/bin/sh\nprintf "%s\\0" "${0##*/}" "$PWD" "$#" "$@" > "$NPP_TEST_TERMINAL_LOG"\n'
    for name in ("konsole", "custom-terminal"):
        program = bin_dir / name
        program.write_text(recorder)
        program.chmod(0o700)
    system = profile.directory / "system"
    system.mkdir()
    profile.env.update(XDG_CURRENT_DESKTOP="KDE", XDG_CONFIG_DIRS=str(system), XDG_DATA_DIRS=str(system))
    profile.env.pop("TERMINAL", None)
    user_config = Path(profile.env["XDG_CONFIG_HOME"]) / "kdeglobals"

    def launch(local, system_config, program, args):
        user_config.write_text("[General]\n" + local + "\n")
        (system / "kdeglobals").write_text("[General]\n" + system_config + "\n")
        logfile.unlink()
        profile.run("kde-terminal", "-nosession", str(named))
        expected = [program, named.parent, str(len(args)), *args, ""]
        actual = logfile.read_bytes().split(b'\0')
        assert actual == list(map(os.fsencode, expected)), (actual, expected)

    konsole_args = ["--workdir", str(named.parent)]
    launch("TerminalService=org.kde.konsole.desktop\nTerminalApplication=konsole --profile unused", "", "konsole", konsole_args)
    launch("TerminalApplication=custom-terminal --profile compact", "", "custom-terminal", ["--profile", "compact"])
    reader = shutil.which("kreadconfig6") or shutil.which("kreadconfig5")
    if reader:
        (bin_dir / Path(reader).name).symlink_to(reader)
        launch('TerminalApplication=custom-terminal --profile "My Profile"', "", "custom-terminal", ["--profile", "My Profile"])
        print("PASS KDE config reader preserves the quoted terminal profile as one argument", flush=True)
    launch("TerminalApplication=custom-terminal", "TerminalService=org.obsolete.Fixture.desktop", "konsole", konsole_args)
    assert named.read_bytes() == BODY
    print("PASS KDE terminal arguments, working directory and Konsole fallback for a removed system service", flush=True)

    # A third-party terminal selected through TerminalService: its desktop entry program runs
    # in the document folder for both the plain terminal and PowerShell, without Konsole.
    (bin_dir / "konsole").unlink()
    applications = system / "applications"
    applications.mkdir()
    (applications / "org.test.Terminal.desktop").write_text(
        "[Desktop Entry]\nType=Application\nName=Fixture Terminal\nExec=custom-terminal --profile compact %U\n")
    launch("TerminalService=org.test.Terminal.desktop", "", "custom-terminal", ["--profile", "compact"])
    pwsh = bin_dir / "pwsh"
    profile.env["NPP_TEST_TERMINAL_COMMAND"] = "powershell"
    launch("TerminalService=org.test.Terminal.desktop", "", "custom-terminal",
           ["--profile", "compact", "-e", str(pwsh)])
    print("PASS KDE TerminalService desktop entry program, its fixed arguments, working directory and PowerShell command", flush=True)

    # A quoted program path with spaces and quoted arguments keep their boundaries:
    # an INI reader must not merge them before the desktop entry parsing.
    profile.env.pop("NPP_TEST_TERMINAL_COMMAND", None)
    spaced = profile.directory / "terminal tools"
    spaced.mkdir()
    selected = spaced / "selected-terminal"
    selected.write_text(recorder)
    selected.chmod(0o700)
    (applications / "org.test.QuotedTerminal.desktop").write_text(
        "[Desktop Entry]\nType=Application\nName=Quoted Fixture\nIcon=quoted-icon\n"
        f'Exec="{selected}" --label "my profile" %i percent-%% %c\n')
    launch("TerminalService=org.test.QuotedTerminal.desktop", "", "selected-terminal",
           ["--label", "my profile", "--icon", "quoted-icon", "percent-%", "Quoted Fixture"])
    print("PASS KDE desktop entry keeps quoted program path and argument boundaries, expands documented field codes", flush=True)

    # xdg-terminal-exec keeps priority over the configured KDE service when it is available.
    terminal.write_text('#!/bin/sh\nprintf "%s\\0" "${0##*/}" "$PWD" "$#" "$@" > "$NPP_TEST_TERMINAL_LOG"\n')
    terminal.chmod(0o700)
    profile.env.pop("NPP_TEST_TERMINAL_COMMAND", None)
    launch("TerminalService=org.test.Terminal.desktop", "", "xdg-terminal-exec", ["--dir=" + str(named.parent)])
    terminal.unlink()
    print("PASS xdg-terminal-exec takes priority over the KDE TerminalService selection", flush=True)

    # Without pwsh no terminal launches and the failure dialog names the folder; the probe closes it.
    pwsh.rename(bin_dir / "pwsh-away")
    profile.env["NPP_TEST_TERMINAL_COMMAND"] = "powershell"
    logfile.unlink()
    user_config.write_text("[General]\nTerminalService=org.test.Terminal.desktop\n")
    (system / "kdeglobals").write_text("[General]\n")
    profile.run("kde-terminal", "-nosession", str(named))
    assert not logfile.exists(), logfile.read_bytes() if logfile.exists() else None
    (bin_dir / "pwsh-away").rename(pwsh)
    profile.env.pop("NPP_TEST_TERMINAL_COMMAND", None)
    assert named.read_bytes() == BODY
    print("PASS PowerShell command reports the failure and launches nothing when pwsh is not installed", flush=True)


def exercise(root, env):
    # No service directories: this bus cannot activate a desktop file manager.
    sock = "unix:abstract=npp-folders-" + uuid4().hex
    config = root / "bus.conf"
    config.write_text(f"""<busconfig><type>session</type><listen>{sock}</listen><auth>EXTERNAL</auth>
<policy context="default"><allow own="*"/><allow send_destination="*"/><allow receive_sender="*"/></policy></busconfig>""")
    daemon_env = {k: v for k, v in env.items() if k != "LD_PRELOAD"}
    with subprocess.Popen(["dbus-daemon", "--nofork", "--config-file=" + str(config), "--print-address=1"],
                          stdout=subprocess.PIPE, env=daemon_env) as bus:
        try:
            assert select.select([bus.stdout], [], [], 6)[0], "private bus did not start"
            address = bus.stdout.readline().decode().strip()
            assert address.split(",")[0] == sock, address
            for language in ("english", "russian"):
                p = Profile(root / language, env)
                named = p.directory / FOLDER / FILE
                named.parent.mkdir()
                named.write_bytes(BODY)
                left = p.directory / LEFT
                right = p.directory / RIGHT
                left.write_text(LEFT)
                right.write_text(RIGHT)
                doc = ET.Element("NotepadPlus")
                session = ET.SubElement(doc, "Session", activeView="0")
                for view, files, index in (("mainView", [left, named], "0"), ("subView", [named, right], "1")):
                    group = ET.SubElement(session, view, activeIndex=index)
                    for f in files:
                        ET.SubElement(group, "File", filename=str(f))
                xml = p.directory / "views.xml"
                ET.ElementTree(doc).write(xml, encoding="utf-8")
                prefs = Path(p.env["XDG_CONFIG_HOME"]) / "notepad-plus-plus/linux-preview.ini"
                prefs.parent.mkdir()
                prefs.write_text("[File]\nAuto-detection=no\n")
                bin_dir = p.directory / "test-bin"
                bin_dir.mkdir()
                terminal = bin_dir / "xdg-terminal-exec"
                terminal.write_text('#!/bin/sh\nprintf "%s\\0" "$PWD" "$#" "$@" > "$NPP_TEST_TERMINAL_LOG"\n')
                terminal.chmod(0o700)
                pwsh = bin_dir / "pwsh"
                pwsh.write_text("#!/bin/sh\nexit 0\n")
                pwsh.chmod(0o700)
                logfile = p.directory / "terminal.log"
                p.env.update(DBUS_SESSION_BUS_ADDRESS=address, NPP_TEST_FOLDER_BUS=address, NPP_UI_LANGUAGE=language,
                             NPP_TEST_FILE_URI=named.as_uri(), NPP_TEST_LEFT_URI=left.as_uri(), NPP_TEST_TERMINAL_LOG=str(logfile),
                             NPP_TEST_PWSH=str(pwsh), PATH=str(bin_dir), TERMINAL=str(terminal))
                p.run("desktop-folders", "-openSession", str(xml))
                assert named.read_bytes() == BODY and left.read_text() == LEFT and right.read_text() == RIGHT
                assert logfile.read_bytes().split(b'\0') == [os.fsencode(named.parent), b"3", os.fsencode("--dir=" + str(named.parent)), b"--", os.fsencode(pwsh), b""]
                records = ET.parse(p.session / "session.xml").findall("./Session/*/File")
                clones = [f for f in records if f.get("filename") == str(named)]
                assert len(clones) == 2 and clones[0].get("linuxId") == clones[1].get("linuxId")
                ref = clones[0].get("backupFilePath")
                assert ref and (p.session / ref).read_bytes() == BODY + b"unsaved"
                print(f"PASS {language}: native menu and secondary tab, encoded file URI, private DBus error and missing-service fallback, terminal and PowerShell directories, disabled commands and unchanged disk bytes", flush=True)
                if language == "russian":
                    check_kde_terminals(p, named, terminal, logfile)
        finally:
            bus.terminate()
            bus.wait(timeout=6)


if __name__ == "__main__":
    main(exercise, Path(__file__).with_suffix(".cpp"))
