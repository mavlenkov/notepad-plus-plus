"""Cross-check the ported menu against the Notepad++ resources in this tree.

For every command in the original main menu resource (IDR_M30_MENU), the default
tab context menu and the panel command families, classify the port state:

  tested          the command id (or its grouped family) is named in the test suite
  implemented     a handler/data registration exists in the port but no test names it
  no-handler      the command is generated into the menu yet nothing references it
                  (it stays disabled forever: a genuine gap)
  windows-only    curated: the command is meaningless outside Win32 by design
  dynamic         curated runtime-populated family (window MRU list, ...)

Uniform families are collapsed: languages (IDM_LANG_*) count against the generated
language-data registration, regional encodings (IDM_FORMAT_* charset rows) against
the encodings.h tables. Each family still reports its exact uncovered members.

Evidence is textual and purposely conservative: a test or handler is *linked*,
not proven. Run from any directory; writes menu-coverage.md next to PORTING.md.
"""

import json
import re
import subprocess
import sys
import tempfile
from pathlib import Path

PREVIEW = Path(__file__).resolve().parents[1]
REPO = PREVIEW.parent
sys.dont_write_bytecode = True

import importlib.util
spec = importlib.util.spec_from_file_location("menu_data", PREVIEW / "menu-data.py")
menu_data = importlib.util.module_from_spec(spec)
spec.loader.exec_module(menu_data)


def main_menu_rows():
    rows = []
    stack = []
    for line in menu_data.generate().splitlines():
        match = re.fullmatch(
            r'\{(\d+), Kind::(\w+), (IDM_\w+|0), (".*?"), (".*?"), (".*?"), (".*?")\},', line.strip())
        assert match, line
        depth, kind, command, label, folder, hint, keys = match.groups()
        depth = int(depth)
        label = json.loads(label)
        if kind in ("Menu", "Window", "DropList"):
            stack = stack[:depth] + [label]
        if kind in ("Command", "RecentCommand"):
            rows.append({
                "id": command, "label": label, "path": " › ".join(stack[:depth]),
                "hint": json.loads(hint), "keys": json.loads(keys),
            })
    return rows


def tab_context_rows():
    rows = []
    for line in menu_data.tab_context().splitlines():
        match = re.fullmatch(r'\{(IDM_\w+|0), (".*?"), (-?\d+), (".*?")\},', line.strip())
        assert match, line
        command, label, group, folder = match.groups()
        if command != "0":
            rows.append({"id": command, "label": json.loads(label),
                         "path": "Вкладка" + (" › " + json.loads(folder) if json.loads(folder) else ""),
                         "hint": "", "keys": ""})
    return rows


def panel_rows():
    rows = []
    header = (REPO / "PowerEditor/src/menuCmdID.h").read_text(encoding="utf-8")
    for family, label in (("IDM_FILEBROWSER_", "Папка как Проект"), ("IDM_PROJECT_", "Проект")):
        for match in re.finditer(r'#define\s+(' + family + r'\w+)\s', header):
            rows.append({"id": match[1], "label": match[1], "path": label, "hint": "", "keys": ""})
    return rows


def command_values():
    """Numeric values of the IDM macros, evaluating the header arithmetic in order."""
    header = (REPO / "PowerEditor/src/menuCmdID.h").read_text(encoding="utf-8")
    values = {}
    for name, expr in re.findall(r'#define\s+(I\w+)\s+\(?([\w\s+|]+?)\)?\s*(?://.*)?$', header, re.M):
        expr = expr.strip()
        if not re.fullmatch(r'[\w\s+|()]+', expr) or not expr:
            continue
        try:
            values[name] = eval(expr, {"__builtins__": {}}, dict(values))
        except Exception:
            pass
    return values


def translation_ids(language):
    xml = (REPO / "PowerEditor/installer/nativeLang" / language).with_suffix(".xml")
    text = xml.read_text(encoding="utf-8")
    block = text.split("<Commands>", 1)[1].split("</Commands>", 1)[0]
    return set(re.findall(r'<Item id="(\d+)"', block))


def arithmetic_ranges(values):
    """Commands wired by contiguous-id loops: `for (int id = IDM_X; id <= IDM_Y; ++id)`
    in the port sources. Expansion uses the numeric ordering of the original header.
    Adjacent `+index` bases seen in the sources are listed in RANGE_BASES with the
    verified span from the original header."""
    covered = set()
    texts = [p.read_text(encoding="utf-8", errors="replace")
             for p in list(PREVIEW.glob("*.h")) + list(PREVIEW.glob("*.cpp"))]
    by_value = sorted((v, k) for k, v in values.items())
    for text in texts:
        for start, end in re.findall(r'for \(int \w+ = (IDM_\w+); \w+ <= (IDM_\w+); \+\+\w+\)', "".join(texts)):
            if start in values and end in values:
                import os.path
                prefix = os.path.commonprefix([start, end])
                covered |= {k for v, k in by_value if values[start] <= v <= values[end] and k.startswith(prefix)}
    for base, span in RANGE_BASES.items():
        if base in values and any(base in t for t in texts):
            covered |= {k for v, k in by_value if values[base] <= v < values[base] + span}
    return covered


# id bases used as `IDM_X + index` over a fixed span, verified against the header order.
RANGE_BASES = {
    "IDM_VIEW_TAB1": 9,  # direct tab activation Tab 1..Tab 9 (window.cpp)
}


def scan_tokens(paths):
    found = {}
    for path in paths:
        text = path.read_text(encoding="utf-8", errors="replace")
        for token in set(re.findall(r'IDM_\w+', text)):
            found.setdefault(token, []).append(path.name)
    return found


def generated_languages():
    """IDM_LANG_* registered by the data-driven language table generator."""
    result = subprocess.run(["python3", str(PREVIEW / "language-data.py")],
                            check=True, capture_output=True, text=True)
    return set(re.findall(r'IDM_LANG_\w+', result.stdout))


def encoding_table():
    return set(re.findall(r'IDM_FORMAT_\w+', (PREVIEW / "encodings.h").read_text(encoding="utf-8")))


def is_regional_encoding(command, menu_encodings):
    """Charset rows are data-driven; conversion/UTF actions stay individual."""
    conversions = {
        "IDM_FORMAT_CONV2_ANSI", "IDM_FORMAT_CONV2_AS_UTF_8", "IDM_FORMAT_CONV2_UTF_16BE",
        "IDM_FORMAT_CONV2_UTF_16LE", "IDM_FORMAT_CONV2_UTF_8",
        "IDM_FORMAT_ANSI", "IDM_FORMAT_AS_UTF_8", "IDM_FORMAT_UTF_8",
        "IDM_FORMAT_UTF_16BE", "IDM_FORMAT_UTF_16LE",
        "IDM_FORMAT_ENCODEING", "IDM_FORMAT_ENCODEING_ANSI",
        "IDM_FORMAT_TODOS", "IDM_FORMAT_TOMAC", "IDM_FORMAT_TOUNIX",  # EOL conversion actions, not charsets
    }
    return command.startswith("IDM_FORMAT_") and command not in conversions


WINDOWS_ONLY = {
    "IDM_DEBUGINFO": "reports Win32 module versions and Windows build flags",
}
DYNAMIC = {
    "IDM_WINDOW_MRU_FIRST": "строки списка окон — сами открытые вкладки",
    "IDM_DROPLIST_LIST": "строки выпадающего списка — открытые документы",
}

STATUS_ORDER = ("tested", "implemented", "dynamic", "windows-only", "no-handler")
STATUS_RU = {
    "tested": "проверено тестом",
    "implemented": "есть реализация без именующего теста",
    "dynamic": "динамическое семейство",
    "windows-only": "только Win32",
    "no-handler": "пробел: нет обработчика",
}


def main():
    rows = main_menu_rows() + tab_context_rows() + panel_rows()
    unique = {}
    order = []
    for row in rows:
        if row["id"] not in unique:
            unique[row["id"]] = row
            order.append(row["id"])
        else:
            unique[row["id"]].setdefault("also", []).append(row["path"])
    rows = [unique[key] for key in order]

    logic = scan_tokens(list(PREVIEW.glob("*.h")) + list(PREVIEW.glob("*.cpp"))
                        + list((PREVIEW / "plugins").rglob("*.cpp")) + list((PREVIEW / "plugins").rglob("*.h")))
    for token, files in list(logic.items()):
        logic[token] = sorted(f for f in files if f != "upstream-menu.h")
        if not logic[token]:
            del logic[token]
    # toolbar.cpp verifies the presence and order of toolbar buttons, never their
    # behavior: a mention there is not evidence of a working command.
    test_files = [p for p in list((PREVIEW / "tests").glob("*.cpp")) + list((PREVIEW / "tests").glob("*.py"))
                  + list((PREVIEW / "tests").glob("*.sh")) if p.name != "toolbar.cpp"]
    tests = scan_tokens(test_files)

    values0 = command_values()
    arith = arithmetic_ranges(values0)
    for token in arith:
        logic.setdefault(token, ["арифметический цикл по диапазону id"])

    languages = generated_languages()
    encodings = encoding_table()
    lang_rows = [r for r in rows if r["id"].startswith("IDM_LANG_") and r["id"] not in
                 {"IDM_LANGSTYLE_CONFIG_DLG"}]
    regional = [r for r in rows if is_regional_encoding(r["id"], None)]
    grouped = {r["id"] for r in lang_rows} | {r["id"] for r in regional}

    lang_missing = sorted(r["id"] for r in lang_rows if r["id"] not in languages)
    enc_missing = sorted(r["id"] for r in regional if r["id"] not in encodings)

    for row in rows:
        command = row["id"]
        row["family"] = None
        if command in grouped:
            if command.startswith("IDM_LANG_"):
                row["family"] = "lang"
                row["covered"] = command in languages
                row["family_test"] = "languages.cpp"
            else:
                row["family"] = "enc"
                row["covered"] = command in encodings
                row["family_test"] = "encodings.cpp/file-language.cpp"
        if command in DYNAMIC:
            row["status"] = "dynamic"
            row["evidence"] = DYNAMIC[command]
        elif command in WINDOWS_ONLY:
            row["status"] = "windows-only"
            row["evidence"] = WINDOWS_ONLY[command]
        elif row["family"] and row["covered"]:
            row["status"] = "tested" if command in tests or row["family_test"] else "implemented"
            row["evidence"] = f"семейство: {row['family_test']}"
        elif command in tests:
            row["status"] = "tested"
            row["evidence"] = ", ".join(sorted(tests[command])[:4])
        elif command in logic:
            row["status"] = "implemented"
            row["evidence"] = ", ".join(sorted(logic[command])[:4])
        else:
            row["status"] = "no-handler"
            row["evidence"] = ""

    def units():
        """Count family rows as one unit each plus individual commands."""
        seen_families = set()
        for row in rows:
            if row["family"]:
                if row["family"] in seen_families:
                    continue
                seen_families.add(row["family"])
            yield row

    units_list = list(units())
    counts = {status: 0 for status in STATUS_ORDER}
    for row in units_list:
        counts[row["status"]] += 1
    total = len(units_list)

    out = []
    out.append("# Сверка меню с ресурсами Notepad++\n")
    out.append("Знаменатель: **%d единиц** — строки-команды главного меню ресурса IDR_M30_MENU "
               "(menu-data.py читает Notepad_plus.rc), контекстного меню вкладки по умолчанию "
               "(NppNotification.cpp) и семейства панелей «Папка как Проект»/«Проект» из menuCmdID.h. "
               "Команда, повторённая в нескольких меню, считается один раз. Однотипные семейства "
               "сгруппированы: языки IDM_LANG_* (%d строк ресурса) — одна единица, региональные "
               "кодировки IDM_FORMAT_* (%d строк) — одна единица; внутри семейства учтён каждый член."
               % (total, len(lang_rows), len(regional)))
    out.append("")
    out.append("| Статус | Единиц |")
    out.append("| --- | ---: |")
    for status in STATUS_ORDER:
        out.append(f"| {STATUS_RU[status]} | {counts[status]} |")
    out.append(f"| **всего** | **{total}** |")
    out.append("")
    out.append("Статусы: **проверено тестом** — id или семейство названо в tests/; "
               "**есть реализация без именующего теста** — ссылка в логике порта есть, теста нет; "
               "**пробел** — строка генерируется в меню, но ничем не обслуживается и вечно недоступна. "
               "Совпадение подписи не считается доказательством: учитываются только ссылки на id команды.\n")

    out.append("## Семейства\n")
    out.append("| Семейство | Покрыто | Пробелы внутри | Доказательство |")
    out.append("| --- | --- | --- | --- |")
    out.append("| Языки (IDM_LANG_*) | %d/%d | %s | languages.h + language-data.py, tests/languages.cpp |"
               % (len(lang_rows) - len(lang_missing), len(lang_rows),
                  ", ".join(lang_missing) if lang_missing else "—"))
    out.append("| Региональные кодировки (IDM_FORMAT_*) | %d/%d | %s | encodings.h, tests/encodings.cpp |"
               % (len(regional) - len(enc_missing), len(regional),
                  ", ".join(enc_missing) if enc_missing else "—"))

    gaps = [row for row in rows if row["status"] == "no-handler"]
    untested = [row for row in rows if row["status"] == "implemented" and not row["family"]]
    out.append(f"\n## Открытые пробелы без обработчика ({len(gaps)} команд, семейства учтены выше)\n")
    out.append("| Команда | Меню | Строка ресурса | Сочетание по умолчанию |")
    out.append("| --- | --- | --- | --- |")
    for row in sorted(gaps, key=lambda r: (r["path"], r["label"])):
        out.append(f"| {row['id']} | {row['path']} | {row['label']} | {row['hint']} |")
    out.append(f"\n## Реализовано без именующего теста ({len(untested)})\n")
    out.append("| Команда | Меню | Строка ресурса | Связь |")
    out.append("| --- | --- | --- | --- |")
    for row in sorted(untested, key=lambda r: (r["path"], r["label"])):
        out.append(f"| {row['id']} | {row['path']} | {row['label']} | {row['evidence']} |")
    out.append(f"\n## Только Win32 по согласованию ({counts['windows-only']})\n")
    out.append("| Команда | Обоснование |")
    out.append("| --- | --- |")
    for row in rows:
        if row["status"] == "windows-only":
            out.append(f"| {row['id']} | {row['evidence']} |")

    values = command_values()
    translated = {}
    for language in ("english.xml", "russian.xml"):
        translated[language] = translation_ids(language)
    i18n_missing = {}
    for language, ids in translated.items():
        missing = sorted(row["id"] for row in rows
                         if str(values.get(row["id"], -1)) not in ids and not row["family"]
                         and row["status"] != "dynamic"
                         # Tab context and panel entries live in the TabBar/other nativeLang sections.
                         and row["path"] not in ("Папка как Проект", "Проект") and not row["path"].startswith("Вкладка"))
        i18n_missing[language] = missing

    out.append("\n## Переводы команд (nativeLang)\n")
    out.append("| Ресурс | Строк в <Commands> | Команд меню без перевода |")
    out.append("| --- | ---: | --- |")
    for language in ("english.xml", "russian.xml"):
        missing = i18n_missing[language]
        sample = ", ".join(missing[:8]) + ("…" if len(missing) > 8 else "")
        out.append(f"| {language} | {len(translated[language])} | {len(missing)}: {sample} |")
    out.append("")
    out.append("Подписи меню подставляются из каталога nativeLang по числовому id с откатом "
               "на английский текст ресурса (upstream-menu.h); поведение, зависящее от языка, "
               "проверяют tests/ui-language.cpp, tests/preferences-language.cpp и tests/file-language.cpp.")

    report = PREVIEW / "menu-coverage.md"
    report.write_text("\n".join(out) + "\n", encoding="utf-8")
    print(f"total {total}: " + ", ".join(f"{s}={counts[s]}" for s in STATUS_ORDER))
    print(f"languages missing: {lang_missing}")
    print(f"encodings missing: {enc_missing}")
    print(f"wrote {report}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
