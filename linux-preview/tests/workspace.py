"""Exercise Folder as Workspace in real editor processes on a private X11 display."""

import os
from pathlib import Path
import sys

sys.dont_write_bytecode = True
from sessions import Profile, main, work

PROJECT = "Метеостанция"
ARCHIVE = "Метеостанция-архив"
SOURCE = "src/датчики/температура.rs"
NOTES = "Заметки.txt"
RUST = """//! Показания датчиков метеостанции.

pub struct Измерение {
    pub датчик: &'static str,
    pub температура: f64,
}

pub fn средняя(измерения: &[Измерение]) -> Option<f64> {
    if измерения.is_empty() {
        return None;
    }
    let сумма: f64 = измерения.iter().map(|запись| запись.температура).sum();
    Some(сумма / измерения.len() as f64)
}
"""


def exercise(root, env):
    for language in ("english", "russian"):
        profile = Profile(root / language, env)
        profile.env["NPP_UI_LANGUAGE"] = language
        project = profile.directory / PROJECT
        deep = project / SOURCE
        deep.parent.mkdir(parents=True)
        deep.write_text(RUST)
        (project / "README.md").write_text("# Метеостанция\n\nДатчики и расчёт средней температуры.\n")
        (project / "src/main.rs").write_text("mod датчики;\n\nfn main() {}\n")
        (project / ".editorconfig").write_text("root = true\n")
        (project / ".скрытая").mkdir()
        archive = profile.directory / ARCHIVE
        archive.mkdir()
        (archive / "архив.csv").write_text("дата,температура\n")
        cli = profile.directory / "Отчёты"
        cli.mkdir()
        notes = profile.directory / NOTES
        notes.write_text("Заметки к проекту.\n")
        bin_dir = profile.directory / "test-bin"
        bin_dir.mkdir()
        terminal = bin_dir / "xdg-terminal-exec"
        terminal.write_text('#!/bin/sh\nprintf "%s\\0" "$PWD" "$#" "$@" > "$NPP_TEST_TERMINAL_LOG"\n')
        terminal.chmod(0o700)
        pwsh = bin_dir / "pwsh"
        pwsh.write_text("#!/bin/sh\nexit 0\n")
        pwsh.chmod(0o700)
        profile.env.update(NPP_TEST_TERMINAL_LOG=str(profile.directory / "terminal.log"), NPP_TEST_PWSH=str(pwsh),
                           PATH=str(bin_dir) + os.pathsep + profile.env.get("PATH", ""))

        profile.run("workspace-create", str(notes), str(project / "README.md"))
        print(f"PASS {language}: workspace menus, toolbar, folder chooser, roots, external changes and opening files", flush=True)
        if language == "russian":
            if "--screenshot" in sys.argv[1:]:
                shot = work / "workspace-check/workspace.png"
                shot.parent.mkdir(parents=True, exist_ok=True)
                profile.env["NPP_WORKSPACE_SCREENSHOT"] = str(shot)
            profile.run("workspace-restored")
            profile.env.pop("NPP_WORKSPACE_SCREENSHOT", None)
            profile.run("workspace-nosession", "-nosession")
            profile.run("workspace-hide")
            profile.run("workspace-hidden")
            profile.run("workspace-keep", "-nosession")
            profile.run("workspace-pruned")
            profile.run("workspace-cli", "-nosession", "-openFoldersAsWorkspace", str(cli), str(archive), str(notes))
            profile.run("workspace-final")
            print("PASS restart and -nosession: roots, open branches, selection, dock visibility, saved dirty tab, and CLI folders", flush=True)
        assert notes.read_text() == "Заметки к проекту.\n" and deep.read_text() == RUST

    drop = Profile(root / "drop", env)
    notes = drop.directory / NOTES
    notes.write_text("Заметки для переноса.\n")
    for name in (PROJECT, ARCHIVE, "Отчёты/декабрь", "Большая папка"):
        (drop.directory / name).mkdir(parents=True)
    (drop.directory / "Отчёты/итог.txt").write_text("Все измерения\n")
    (drop.directory / "Отчёты/декабрь/день.csv").write_text("1,-5\n")
    for i in range(201):
        (drop.directory / "Большая папка" / f"{i:03}.txt").touch()
    drop.run("workspace-drop", "-nosession", str(notes))
    assert notes.read_text() == "Заметки для переноса.\n"
    print("PASS editor drops: folders, rejected mixed URLs, nested files, and cancellation for 201 files", flush=True)


if __name__ == "__main__":
    main(exercise, Path(__file__).with_suffix(".cpp"))
