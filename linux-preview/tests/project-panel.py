"""Exercise XML project panels and project searches in real editor processes."""

from pathlib import Path
import sys

sys.dont_write_bytecode = True
from sessions import Profile, main, work

MARKER = "МЕТКА"
REPLACEMENT = "ЗАМЕНА"


def workspace(path, project, entries):
    def node(item, indent):
        if isinstance(item, tuple):
            children = "".join(node(child, indent + "    ") for child in item[1])
            return f'{indent}<Folder name="{item[0]}">\n{children}{indent}</Folder>\n'
        return f'{indent}<File name="{item}" />\n'
    body = "".join(node(item, "        ") for item in entries)
    path.write_text(f'<NotepadPlus>\n    <Project name="{project}">\n{body}    </Project>\n</NotepadPlus>\n', encoding="utf-8")


def use_workspace_extension(profile):
    ini = Path(profile.env["XDG_CONFIG_HOME"]) / "notepad-plus-plus" / "linux-preview.ini"
    ini.parent.mkdir(exist_ok=True)
    ini.write_text("[GUI]\nworkspaceExt=nppwsp\n", encoding="utf-8")


def exercise(root, env):
    for language in ("english", "russian"):
        cli = Profile(root / (language + "-cli"), env)
        cli.env["NPP_UI_LANGUAGE"] = language
        use_workspace_extension(cli)
        workspace(cli.directory / "запуск.NPPWSP", "Проект запуска", ["файл.rs"])
        cli.run("project-open-workspace", "запуск.NPPWSP")
        workspace(cli.directory / "внутри.NPPWSP", "Вложенный проект", ["файл.rs"])
        workspace(cli.directory / "снаружи.NPPWSP", "Внешний проект", ["внутри.NPPWSP", "файл.rs"])
        (cli.directory / "файл.rs").write_text("вложенный файл\n", encoding="utf-8")
        cli.run("project-open-nested", "-nosession", "снаружи.NPPWSP")

        profile = Profile(root / language, env)
        use_workspace_extension(profile)
        profile.env["NPP_UI_LANGUAGE"] = language
        folder = profile.directory / "каталог"
        folder.mkdir()
        (folder / "один.rs").write_text(f"{MARKER} первый\n", encoding="utf-8")
        (folder / "один.txt").write_text(f"{MARKER} текст\n", encoding="utf-8")
        (profile.directory / "корень.rs").write_text("без метки\n", encoding="utf-8")
        (profile.directory / "два.rs").write_text(f"{MARKER} второй\n", encoding="utf-8")
        workspace(profile.directory / "панель-1.xml", "Проект один", [
            ("каталог", ["каталог\\один.rs", "каталог\\один.txt"]), "корень.rs", "отсутствует.rs"])
        workspace(profile.directory / "панель-2.xml", "Проект два", ["два.rs"])
        (profile.directory / "повреждено.xml").write_text("<NotepadPlus><Project name=\"broken\">", encoding="utf-8")
        profile.run("project-panels")
        profile.run("project-restart")
        profile.run("project-nosession", "-nosession")
        assert MARKER not in (folder / "один.rs").read_text(encoding="utf-8")
        assert REPLACEMENT in (profile.directory / "два.rs").read_text(encoding="utf-8")
        print(f"PASS {language}: XML project trees, editing commands, selected-panel search/replace and restart", flush=True)


if __name__ == "__main__":
    main(exercise, Path(__file__).with_suffix(".cpp"), work / "project-panel-check")
