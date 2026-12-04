"""Exercise session recovery in the real editor on a private X11 display."""

import os
from pathlib import Path
import resource
import select
import signal
import subprocess
import sys
import tempfile
import time
from xml.etree import ElementTree
import private_desktop


preview = Path(__file__).resolve().parents[1]
work = preview / "work"
clean = "внешний.txt"
edited = "правки.txt"
original = b"alpha\r\nbeta\r\n"
external = b"changed by a different process\r\n"
draft = "draft 🌍\r\nещё строка\r\n".encode()


class Profile:
    def __init__(self, directory, base_env):
        self.directory = directory
        self.env = dict(base_env, NPP_UI_LANGUAGE="russian")
        directory.mkdir()
        for var in ("XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_STATE_HOME", "XDG_CACHE_HOME",
                    "XDG_RUNTIME_DIR", "TMPDIR", "HOME"):
            if var == "XDG_RUNTIME_DIR" and var in base_env:
                continue  # shared harness-private runtime: compositor sockets cannot live on the long profile path
            path = directory / var.lower()
            path.mkdir(mode=0o700)
            self.env[var] = str(path)
        self.session = Path(self.env["XDG_CONFIG_HOME"]) / "notepad-plus-plus" / "session"
        (directory / clean).write_bytes(b"external line one\nline two\n")
        (directory / edited).write_bytes(original)

    binary = work / "npp-linux-preview"

    def run(self, stage, *paths):
        env = dict(self.env, NPP_SESSION_TEST_STAGE=stage)
        with subprocess.Popen([self.binary, *paths], env=env, cwd=self.directory) as app:
            try:
                if stage.endswith("-crash"):
                    checkpoint = self.last_edit_backed_up if stage == "edit-crash" else lambda: self.file_backed_up(paths[-1], b"!")
                    deadline = time.monotonic() + 25
                    while not checkpoint():
                        if app.poll() is not None or time.monotonic() >= deadline:
                            raise RuntimeError(f"{stage}: editor did not reach the snapshot checkpoint")
                        time.sleep(.08)
                    app.kill()
                    if app.wait(timeout=5) != -signal.SIGKILL:
                        raise RuntimeError(f"{stage}: expected only the test editor to exit via SIGKILL")
                else:
                    code = app.wait(timeout=20)
                    if code:
                        raise RuntimeError(f"{stage}: editor exited with code {code}")
            finally:
                if app.poll() is None:
                    app.kill()
                    app.wait()

    def last_edit_backed_up(self):
        try:
            manifest = ElementTree.parse(self.session / "session.xml")
            for entry in manifest.findall("./Session/mainView/File"):
                name = entry.get("backupFilePath")
                if entry.get("filename") == str(self.directory / edited) and name and Path(name).name == name:
                    return (self.session / name).read_bytes().endswith("последняя правка".encode())
        except FileNotFoundError:
            pass  # First snapshot, or a newly published generation.
        return False

    def file_backed_up(self, name, suffix):
        try:
            manifest = ElementTree.parse(self.session / "session.xml")
            for entry in manifest.findall("./Session/mainView/File"):
                backup = entry.get("backupFilePath")
                if entry.get("filename") == str(self.directory / name) and backup and Path(backup).name == backup:
                    return (self.session / backup).read_bytes().endswith(suffix)
        except FileNotFoundError:
            pass  # First snapshot, or a newly published generation.
        return False

    def has_draft(self):
        return any(draft in path.read_bytes() for path in self.session.rglob("*") if path.is_file())


def exercise(root, env):
    # A regional default for new tabs must not reinterpret a valid UTF-8 file containing NUL.
    for stage, locale, option, page, contents in (
        ("defaults-nul", "C.UTF-8", "false", 1251, b"abc\0def"),
        ("defaults-ansi", "ru_RU.cp1251", "false", -1, b"plain"),
        ("defaults-utf8", "ru_RU.cp1251", "true", -1, b"plain"),
    ):
        profile = Profile(root / stage, env)
        profile.env["LC_ALL"] = locale
        if locale == "ru_RU.cp1251" and subprocess.run(
                ["locale", "charmap"], env=dict(os.environ, LC_ALL=locale), check=False,
                stdout=subprocess.PIPE, stderr=subprocess.DEVNULL).stdout.strip() != b"CP1251":
            print(f"SKIP {stage} requires the ru_RU.cp1251 locale")
            continue
        ini = Path(profile.env["XDG_CONFIG_HOME"]) / "notepad-plus-plus" / "linux-preview.ini"
        ini.parent.mkdir()
        ini.write_text(f"[NewDocDefaultSettings]\nformat=1\nencoding=4\ncodepage={page}\nopenAnsiAsUTF8={option}\n")
        (profile.directory / "input.txt").write_bytes(contents)
        profile.run(stage, "-nosession", "input.txt")
        print(f"PASS {stage} on named files, EOL for single-line input, actual saved bytes and reload")

    titles = Profile(root / "draft-titles", env)
    ini = Path(titles.env["XDG_CONFIG_HOME"]) / "notepad-plus-plus" / "linux-preview.ini"
    ini.parent.mkdir()
    options = "[NewDocDefaultSettings]\naddNewDocumentOnStartup=true\nuseContentAsTabName="
    ini.write_text(options + "true\n")
    titles.run("draft-create", clean)
    entries = ElementTree.parse(titles.session / "session.xml").findall("./Session/*/File")
    assert [e.get("filename") for e in entries if e.get("linuxContentNamed") == "yes"] == [
        "План & сроки.rs", "План & сроки.rs", "Задачи"]
    ini.write_text(options + "false\n")
    titles.run("draft-restored")
    titles.run("draft-no-session", "-nosession", clean)
    ini.write_text(options + "true\n[Backup]\nRememberSession=false\n")
    titles.run("draft-no-remember", clean)
    print("PASS startup drafts, first-line titles, collisions across views, Undo and content names after restart")

    codes = Profile(root / "encodings", env)
    file = codes.directory / "ambiguous.txt"
    file.write_bytes(bytes.fromhex("c3a9"))
    session = ElementTree.Element("NotepadPlus")
    views = ElementTree.SubElement(session, "Session", activeView="0")
    for group in ("mainView", "subView"):
        view = ElementTree.SubElement(views, group, activeIndex="0")
        ElementTree.SubElement(view, "File", filename=str(file), encoding="1252")
    ElementTree.ElementTree(session).write(codes.directory / "input.xml", encoding="utf-8")
    codes.run("encoding-import", "-openSession", "input.xml")
    for path in (codes.directory / "exported.xml", codes.session / "session.xml"):
        entries = ElementTree.parse(path).findall("./Session/*/File")
        assert len(entries) == 2 and all(entry.get("encoding") == "1252" for entry in entries)
    codes.run("encoding-convert")
    entries = ElementTree.parse(codes.session / "session.xml").findall("./Session/*/File")
    assert len(entries) == 2 and all(e.get("linuxCurrentEncoding") == "0" and e.get("linuxSavedEncoding") == "1252"
                                     and e.get("linuxDirty") == "yes" for e in entries)
    assert file.read_bytes() == bytes.fromhex("c3a980")
    codes.run("encoding-recovered")
    assert file.read_bytes() == "Ã©€".encode()
    print("PASS manual and automatic session encoding, shared CP1252 monitor, recovery and save of pending UTF-8 conversion")

    alias = Profile(root / "duplicate-bytes", env)
    alias_file = alias.directory / "alias.txt"
    alias_file.write_bytes(bytes.fromhex("eeef"))
    alias.run("alias-edit", "alias.txt")
    entry = ElementTree.parse(alias.session / "session.xml").find("./Session/mainView/File")
    assert entry.get("linuxNonRoundtripEncoding") == "932" and alias_file.read_bytes() == bytes.fromhex("eeef")
    alias.run("alias-recovered")
    assert alias_file.read_bytes() == "ⅰ!".encode()
    print("PASS CP932 original spellings survive restart recovery, save and explicit UTF-8 conversion")

    # Batch replacement crash consistency: the successful Replace in Files
    # publishes disk bytes, the live document and the save point before any
    # session snapshot — an immediate hard exit must recover exactly that.
    repl = Profile(root / "replcrash", env)
    scan = repl.directory / "скан"
    scan.mkdir()
    scan_original = "метка первая\r\n".encode() + b"\0" + "метка вторая\r\n".encode()
    (scan / "замена.txt").write_bytes(b"\xef\xbb\xbf" + scan_original)
    (scan / "соседний.txt").write_bytes("метка соседняя\r\n".encode())
    repl.run("replcrash-prepare", "скан/замена.txt")
    repl.run("replcrash-verify")
    expected_disk = b"\xef\xbb\xbf" + b"Q" + scan_original.replace("метка".encode(), "итог".encode())
    assert (scan / "замена.txt").read_bytes() == expected_disk, "published bytes survive the crash"
    print("PASS batch-replacement crash recovery: published state restored, unrelated draft kept, disk exact")

    mixed = Profile(root / "spellings", env)
    (mixed.directory / "mixed.txt").write_bytes(bytes.fromhex("eeeffa4061"))
    mixed.run("spell-edit", "mixed.txt")
    assert mixed.directory.joinpath("mixed.txt").read_bytes() == bytes.fromhex("eeeffa4061") + b"z"
    print("PASS mixed CP932 spellings: adjacent deletions differ, Undo exact, rejection and shared-view edits")

    life = Profile(root / "spell-life", env)
    (life.directory / "life.txt").write_bytes(bytes.fromhex("eeeffa4061"))
    (life.directory / "other.txt").write_bytes(b"ordinary text\n")
    life.run("spell-life", "life.txt", "other.txt")
    assert life.directory.joinpath("life.txt").read_bytes() == bytes.fromhex("eeeffa4061") + b"x"
    print("PASS spelling lifecycle: shared-view close, undo, save, unrelated open/close recycling")

    viewport = Profile(root / "viewport", env)
    wide, wrapped = "wide.txt", "folds.rs"
    (viewport.directory / wide).write_text(("abcdefghij" * 40 + "\n") * 1800)
    (viewport.directory / wrapped).write_text("".join(
        f'fn sample_{n}() {{\n    let text = "' + "wrap this line " * 38 + '";\n    println!("{text}");\n}\n'
        for n in range(360)
    ))
    viewport.run("viewport-save", wide, wrapped)
    viewport.run("viewport-active-wrapped")
    viewport.run("viewport-quick-close")
    viewport.run("viewport-active-plain")
    viewport.run("viewport-user-scroll")
    print("PASS large-file vertical and horizontal scroll, wrapped sublines, folds, quick close and edits before paint")
    selections = Profile(root / "selections", env)
    names = ["stream.txt", "rectangle.txt", "lines.txt", "thin.txt"]
    for name in names:
        (selections.directory / name).write_text("0123456789\n" * 6)
    selections.run("selections-save", *names)
    selections.run("selections-open")
    print("PASS stream, rectangular, line and thin selection modes, anchor direction and plain arrow after restart")
    if sys.argv[1:] == ["--viewport"]:
        return

    logs = Profile(root / "monitoring", env)
    logs.run("monitor-save", "-monitor", clean, edited)
    for manifest in (logs.session / "session.xml", logs.directory / "logs.xml"):
        files = ElementTree.parse(manifest).findall("./Session/*/File")
        assert [entry.get("userReadOnly") for entry in files] == ["yes", "no", "no"], manifest
    logs.run("monitor-restore")
    logs.run("monitor-import", "-nosession", "-openSession", "logs.xml")
    (logs.directory / "-monitor").write_bytes(original)
    logs.run("monitor-literal", "-nosession", "--", "-monitor")
    print("PASS -monitor on multiple files, literal option after --, transient monitor and manual locks in both session formats")

    divergent = Profile(root / "divergence", env)
    divergent.run("retain-external-change", edited)
    divergent.run("recover-external-change")
    print("PASS declined external revision survives restart, undo and a second overwrite decision")

    normal = Profile(root / "normal", env)
    normal.run("edit-close", clean, edited)
    assert (normal.directory / edited).read_bytes() == original
    assert normal.has_draft(), "ordinary exit flushed the untitled backup"
    normal.run("no-session", "-nosession")
    normal.run("demo", "--demo")
    # A clean tab must use the external version even if its path has previously been saved in a session.
    (normal.directory / clean).write_bytes(external)
    normal.run("cancel")
    assert (normal.directory / edited).read_bytes() == original
    normal.run("discard")
    assert (normal.directory / edited).read_bytes() == original and not normal.has_draft()
    normal.run("only-clean")
    normal.run("empty")
    print("PASS quick exit and restart, tab order, selections, external clean file, -nosession, demo, cancel and discard")

    crash = Profile(root / "crash", env)
    crash.run("edit-crash", clean, edited)
    assert (crash.directory / edited).read_bytes() == original
    crash.run("restored")
    assert (crash.directory / edited).read_bytes() == original
    (crash.directory / edited).write_bytes(external)
    crash.run("conflict")
    print("PASS SIGKILL after periodic snapshot, dirty file and untitled recovery, external overwrite confirmation")

    # Clear Change History must not lose the unsaved-text state in snapshots:
    # UTF-8 BOM + CRLF file, append "!", clear the history, crash, recover.
    # The legacy variant rewrites linuxTextDirty to "no" — exactly what the
    # defective preview wrote — and the recovery must still restore the edit
    # as unsaved, because equal encodings and no acknowledged external change
    # leave dirtyBeyondUndo as the only possible source of that combination.
    for legacy in (False, True):
        tag = "clear-history-legacy" if legacy else "clear-history"
        profile = Profile(root / tag, env)
        bom = "бом.txt"
        original_bom = b"\xef\xbb\xbfalpha\r\nbeta\r\n"
        (profile.directory / bom).write_bytes(original_bom)
        profile.run("clear-history-crash", clean, bom)
        assert (profile.directory / bom).read_bytes() == original_bom
        if legacy:
            manifest = profile.session / "session.xml"
            tree = ElementTree.parse(manifest)
            flipped = 0
            for entry in tree.findall("./Session/mainView/File"):
                if entry.get("filename") == str(profile.directory / bom) and entry.get("linuxTextDirty") == "yes":
                    entry.set("linuxTextDirty", "no")
                    flipped += 1
            assert flipped == 1, "the fixed writer records the cleared-history edit as text-dirty"
            tree.write(manifest, encoding="utf-8", xml_declaration=True)
        profile.run("clear-history-restored")
        assert (profile.directory / bom).read_bytes() == original_bom + b"!"
        assert (profile.directory / clean).read_bytes() == b"external line one\nline two\n"
        print(f"PASS {tag} crash recovery keeps the cleared-history edit unsaved and saves exact BOM/CRLF bytes")

    for option, stage in (("Snapshot", "remember-paths"), ("RememberSession", "empty")):
        profile = Profile(root / option, env)
        if option == "RememberSession":
            profile.run("edit-close", clean, edited)
            assert profile.has_draft(), "previous session exists before turning off session memory"
        settings = Path(profile.env["XDG_CONFIG_HOME"]) / "notepad-plus-plus" / "linux-preview.ini"
        settings.parent.mkdir(exist_ok=True)
        settings.write_text("[Backup]\n" + option + "=false\n", encoding="utf-8")
        profile.run("ask-on-exit", clean, edited)
        assert (profile.directory / edited).read_bytes() == original
        if option == "RememberSession":
            assert not profile.has_draft() and not (profile.session / "session.xml").exists()
            settings.write_text("[Backup]\nRememberSession=true\n", encoding="utf-8")
        profile.run(stage)
    print("PASS disabled snapshots ask before exit, cancel keeps edits, remember-only restores paths, disabling session memory clears prior drafts")


def main(exercise=exercise, probe_source=preview / "tests/sessions.cpp", scratch=work, binary=None):
    if binary is not None:
        Profile.binary = Path(binary)
    scratch.mkdir(parents=True, exist_ok=True)
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
    with tempfile.TemporaryDirectory(prefix="sessions-", dir=scratch) as temp:
        root = Path(temp)
        # The common initialization happens before ANY display server, bus or
        # editor exists: scrubbed environment, private HOME and all XDG
        # directories, private runtime, one real private bus without service
        # directories. Editor profiles still override their own XDG homes per
        # profile; the bus address belongs to the harness and stays.
        env, runtime, bus = private_desktop.prepare(root)
        env.update(QT_QPA_PLATFORM="xcb", QT_QPA_PLATFORMTHEME="generic", XDG_CURRENT_DESKTOP="generic")
        subprocess.run([preview / "run.sh", "--build-only"], env=env, check=True)
        scintilla = preview.parent / "scintilla"
        probe = root / "libsession-probe.so"
        subprocess.run(["c++", "-std=c++17", "-fPIC", "-shared", "-Wall", "-Wextra", "-DSCINTILLA_QT=1",
                        "-I" + str(scintilla / "qt/ScintillaEditBase"), "-I" + str(scintilla / "include"),
                        "-I" + str(scintilla / "src"), "-I" + str(preview.parent / "PowerEditor/src"),
                        probe_source, "@" + str(work / "qt-widgets.flags"),
                        "-o", probe], env=env, check=True)
        display = None
        try:
            with (root / "xvfb.log").open("w+b") as log:
                display, _number = private_desktop.start_xvfb(env, log)
            # ld.so splits LD_PRELOAD on spaces. Search for the probe by name even in a checkout with spaces.
            env["LD_PRELOAD"] = probe.name
            env["LD_LIBRARY_PATH"] = str(root) + (":" + env["LD_LIBRARY_PATH"] if env.get("LD_LIBRARY_PATH") else "")
            exercise(root, env)
        finally:
            private_desktop.stop(display)
            private_desktop.stop(bus)
            private_desktop.release(runtime)


if __name__ == "__main__":
    main()
