#!/usr/bin/env python3
"""Emit the Linux editor's Lexilla configuration from this checkout of Notepad++."""

import json
import re
from pathlib import Path
from xml.etree import ElementTree as ET


SRC = Path(__file__).resolve().parent.parent / "PowerEditor" / "src"
SCINTILLA = SRC / "ScintillaComponent"
KEYWORDS = ("instre1", "instre2", "type1", "type2", "type3", "type4", "type5", "type6", "type7")
CPP_LANGUAGES = {"c", "cpp", "java", "rc", "cs", "actionscript", "swift", "go", "javascript.js", "typescript", "objc"}
MARKUP = {"html", "php", "asp", "jsp"}


def literal(value):
    return json.dumps(value, ensure_ascii=False)


def session_names(labels, commands):
    # Notepad++ writes a language's menu caption in the session XML.
    menu = (SRC / "Notepad_plus.rc").read_text()
    canonical = {cmd: name for name, cmd in re.findall(r'MENUITEM\s+"([^"]+)"\s*,\s*(IDM_LANG_\w+)', menu)
                 if cmd in commands.values()}
    header = (SRC / "menuCmdID.h").read_text()
    menu_base = int(re.search(r"#define\s+IDM\s+(\d+)", header)[1])
    first = menu_base + int(re.search(r"#define\s+IDM_LANG\s+\(IDM\s*\+\s*(\d+)\)", header)[1])
    command_ids = {str(first + int(offset)): cmd for cmd, offset in
                   re.findall(r"#define\s+(IDM_LANG_\w+)\s+\(IDM_LANG\s*\+\s*(\d+)\)", header) if cmd in canonical}
    names = {}
    for lang, cmd in commands.items():
        for name in (labels[lang][1], canonical[cmd]):
            names.setdefault(name, set()).add(cmd)
    names.setdefault("Текст", set()).add(commands["L_TEXT"])  # Legacy Linux session name.
    for path in sorted((SRC.parent / "installer/nativeLang").glob("*.xml")):
        for item in ET.parse(path).findall("./Native-Langue/Menu/Main/Commands/Item"):
            cmd = command_ids.get(item.get("id"))
            name = item.get("name")
            if cmd and name:
                names.setdefault(name, set()).add(cmd)
    unique = {name: next(iter(ids)) for name, ids in names.items() if len(ids) == 1}
    return canonical, unique


def parse_rows(xml_file, section):
    return {row.attrib["name"]: row for row in ET.parse(xml_file).find(section)}


def style_color(style, attribute, mask):
    rgb = style.get(attribute, "")
    if not rgb or not (int(style.get("colorStyle", "3")) & mask):
        return -1
    return int.from_bytes(bytes.fromhex(rgb), "little")


def theme(path):
    groups = {}
    for name, lexer in parse_rows(path, "LexerStyles").items():
        groups[name] = {
            int(style.attrib["styleID"]): (
                style_color(style, "fgColor", 1), style_color(style, "bgColor", 2),
                int(style.get("fontStyle") or 0),
            )
            for style in lexer
        }
    base = parse_rows(path, "GlobalStyles")["Default Style"]
    return groups, (style_color(base, "fgColor", 1), style_color(base, "bgColor", 2))


def find_body(source, declaration):
    start = source.index("{", source.index(declaration))
    # The functions read here contain balanced braces, including local switches.
    depth = 1
    for token in re.finditer(r"[{}]", source[start+1:]):
        depth += 1 if token.group() == "{" else -1
        if not depth:
            return source[start+1:start+1+token.start()]
    raise ValueError(f"Unterminated {declaration}")


def language_sources():
    cpp = (SCINTILLA / "ScintillaEditView.cpp").read_text()
    header = (SCINTILLA / "ScintillaEditView.h").read_text()
    labels = {}
    for key, short, desc, lang, lexer in re.findall(r'\{L"([^"]+)",\s*L"([^"]+)",\s*L"([^"]*)",\s*(L_\w+),\s*"([^"]+)"\}', cpp):
        labels[lang] = (key, short, lexer, desc)
    menu = find_body((SRC / "Notepad_plus.cpp").read_text(), "LangType Notepad_plus::menuID2LangType(")
    commands = {lang: cmd for cmd, lang in re.findall(r"case (IDM_LANG_\w+)\s*:\s*return (L_\w+);", menu)}
    commands.pop("L_USER", None)  # Win32 UDL is a separate lexer, outside the Linux engine build.
    setups = {}
    for match in re.finditer(r"void (set\w+Lexer)\([^)]*\)\s*(?:const\s*)?\{", header):
        body = find_body(header, match.group())
        base = re.search(r"setLexer\((L_\w+),\s*([^;)]+)\);", body)
        if base:
            setups[base[1]] = (base[2], body)
    return labels, commands, setups, cpp


class Table:
    def __init__(self):
        self.rows = []
        self.ranges = {}

    def add(self, rows):
        rows = tuple(rows)
        if rows not in self.ranges:
            self.ranges[rows] = f"{{{len(self.rows)}, {len(rows)}}}"
            self.rows.extend(rows)
        return self.ranges[rows]

    def emit(self, kind, name):
        print(f"inline constexpr {kind} {name}[] = {{")
        for row in self.rows:
            print("    {" + ", ".join(map(str, row)) + "},")
        print("};")


def merge_styles(groups, names):
    merged = {}
    for name in names:
        merged.update(groups.get(name, {}))
    return ((style_id, *values) for style_id, values in sorted(merged.items()))


def config(key, lang, setups, cpp):
    # Most lexers use setLexer(language, list mask, optional substyle base and count).
    # C-family, web languages, Bash and JSON have dedicated setters in ScintillaEditView.
    style_groups = [key]
    word_sets = []
    allocations = []
    properties = {"fold": "1", "fold.compact": "0", "fold.comment": "1"}
    eol_filled = []
    word_chars = ""
    if lang in setups:
        args, body = setups[lang]
        parts = [part.strip() for part in args.split(",")]
        word_sets = [(int(i), key, KEYWORDS[int(i)]) for i in re.findall(r"LIST_(\d)", parts[0])]
        if len(parts) >= 2:
            allocations.append((parts[1], key, 1, int(parts[2]) if len(parts) == 3 else 8))
        chars = re.search(r'SCI_SETWORDCHARS,\s*0,\s*reinterpret_cast<LPARAM>\("([^"]*)"\)', body)
        word_chars = chars[1] if chars else ""
    elif key in CPP_LANGUAGES:
        if key == "objc":
            name = "setObjCLexer"
        elif key == "typescript":
            name = "setTypeScriptLexer"
        elif key == "javascript.js":
            name = "setJsLexer"
        else:
            name = "setCppLexer"
        body = find_body(cpp, f"void ScintillaEditView::{name}(")
        word_sets = [(0, key, "instre1"), (1, key, "type1")]
        if key != "rc":
            word_sets.append((2, "cpp", "type2"))
        if key != "typescript":
            word_sets.append((3, key, "instre2"))
        if key == "objc":
            word_sets.append((4, key, "type2"))
        else:
            allocations.append(("SCE_C_IDENTIFIER", key, 1, 8))
    elif key in MARKUP:
        style_groups = ["html", "javascript", "php", "asp"]
        body = "\n".join(find_body(cpp, f"void ScintillaEditView::{name}(") for name in
                         ["setHTMLLexer", "setEmbeddedJSLexer", "setEmbeddedPhpLexer", "setEmbeddedAspLexer"])
        properties.update({"fold.html": "1", "fold.hypertext.comment": "1"})
        word_sets = [(0,"html","instre1"), (5,"html","instre2"), (1,"javascript","instre1"),
                     (4,"php","instre1"), (2,"vb","instre1")]
        allocations = [("SCE_H_TAG","html",1,4), ("SCE_H_ATTRIBUTE","html",5,4),
                       ("SCE_HJ_WORD","javascript",1,8), ("SCE_HPHP_WORD","php",1,8), ("SCE_HB_WORD","asp",1,8)]
    elif key == "xml":
        body = ""
        properties.update({"lexer.xml.allow.scripts": "0", "fold.html": "1", "fold.hypertext.comment": "1"})
        word_sets = [(5,key,"instre1")]
        allocations = [("SCE_H_ATTRIBUTE", key, 1, 8)]
    elif key in ("json","json5"):
        body = ""
        style_groups = ["json"]
        word_sets = [(0,"json","instre1"),(1,"json","instre2")]
        properties.update({"lexer.json.escape.sequence":"1","lexer.json.allow.comments":"1" if key=="json5" else "0"})
    elif key == "bash":
        body = ""
        word_sets = [(0,key,"instre1")]
        allocations = [("SCE_SH_IDENTIFIER",key,1,4),("SCE_SH_SCALAR",key,5,4)]
    elif key == "tcl":
        body = ""
        word_sets = [(i,key,word) for i,word in enumerate(KEYWORDS)]
    elif key in ("ini","props","normal","nfo"):
        body = ""
        if key in ("ini","props"):
            eol_filled.append("SCE_PROPS_SECTION")
    else:
        raise ValueError(f"No upstream configuration for {key} ({lang})")

    properties.update(re.findall(r'SCI_SETPROPERTY,\s*reinterpret_cast<WPARAM>\("([^"]+)"\),\s*reinterpret_cast<LPARAM>\("([^"]*)"\)', body))
    if key in CPP_LANGUAGES and key not in ("go","javascript.js","typescript"):
        properties.pop("lexer.cpp.backquoted.strings", None)  # guard in setCppLexer
    # Only the legacy JavaScript-styler fallback sets EOL-filled C styles.
    if key != "javascript.js":
        eol_filled.extend(re.findall(r"SCI_STYLESETEOLFILLED,\s*(SCE_\w+),\s*true", body))
    return style_groups, word_sets, allocations, properties, eol_filled, word_chars


def generate():
    xml = parse_rows(SRC / "langs.model.xml", "Languages")
    styles_path = SRC / "stylers.model.xml"
    light, light_base = theme(styles_path)
    dark, dark_base = theme(SRC.parent / "installer/themes/DarkModeDefault.xml")
    stylers = parse_rows(styles_path, "LexerStyles")
    labels, commands, setups, cpp = language_sources()
    lang_enum = find_body((SRC / "MISC/PluginsManager/Notepad_plus_msgs.h").read_text(), "enum LangType")
    lang_types = {name: i for i, name in enumerate(re.findall(r"\bL_\w+\b", re.sub(r"//[^\n]*", "", lang_enum)))}
    canonical, session_aliases = session_names(labels, commands)
    by_key = {labels[lang][0]: (lang, cmd) for lang, cmd in commands.items()}
    texts = {}
    styles, keywords, substyles, properties, fills = (Table() for _ in range(5))
    definitions = []

    def get_words(key, group):
        lang = xml[key].find(f"Keywords[@name='{group}']")
        parts = [lang.text or ""] if lang is not None else []
        for entry in stylers.get(key, ()):
            if entry.get("keywordClass") == group:
                parts.append(entry.text or "")
        words = " ".join(" ".join(parts).split())
        if not words:
            return None
        if words not in texts:
            texts[words] = f"words{len(texts)}"
        return texts[words]

    # Keep langs.xml order: upstream checks extensions from the last language to the first.
    for key, language in xml.items():
        if key not in by_key:
            continue
        lang, command = by_key[key]
        _, _, lexer, description = labels[lang]
        if key in MARKUP:
            lexer = labels["L_HTML"][2]
        names, lists, groups, props, eol, chars = config(key, lang, setups, cpp)
        words = []
        for slot, source, group in lists:
            if item := get_words(source, group):
                words.append((slot, item))
        alloc = []
        for base, source, first, size in groups:
            ids = {style.get("keywordClass"): int(style.attrib["styleID"]) for style in stylers.get(source, ())}
            first_style = ids.get(f"substyle{first}")
            if first_style is None:
                continue
            alloc.append((base, first_style, size))
            for offset in range(size):
                if item := get_words(source, f"substyle{first+offset}"):
                    words.append((first_style+offset, item))
        definitions.append((command, lang_types[lang], literal(canonical[command]), literal(key), literal(description), literal(lexer),
                            literal(language.get("ext","")), literal(chars),
                            literal(language.get("commentLine","")), literal(language.get("commentStart","")), literal(language.get("commentEnd","")),
                            styles.add(merge_styles(light,names)), styles.add(merge_styles(dark,names)),
                            keywords.add(words), substyles.add(alloc),
                            properties.add((literal(k),literal(v)) for k,v in props.items()), fills.add((style,) for style in eol)))
    if len(definitions) != len(commands):
        raise ValueError(f"Missing built-in local language models: {set(by_key) - set(xml)}")

    print("// Generated from Notepad++ model XML, menu command mapping and lexer configuration.")
    print("inline constexpr Detection sessionNames[] = {")
    for name, cmd in sorted(session_aliases.items()):
        print(f"    {{{literal(name)}, {cmd}}},")
    print("};")
    for value, symbol in texts.items():
        print(f"inline constexpr char {symbol}[] = {literal(value)};")
    print(f"inline constexpr int baseColours[][2] = {{{{{light_base[0]}, {light_base[1]}}}, {{{dark_base[0]}, {dark_base[1]}}}}};")
    for table, kind, name in [(styles,"Style","styles"),(keywords,"WordList","wordLists"),(substyles,"Substyle","groups"),
                              (properties,"Property","properties"),(fills,"int","filled"),(None,"Definition","definitions")]:
        if table is None:
            table=Table()
            table.add(definitions)
        table.emit(kind,name)

    buffer = (SCINTILLA / "Buffer.cpp").read_text()
    filename = find_body(buffer, "void Buffer::setFileName(")
    print("inline constexpr Detection fileNames[] = {")
    for condition, lang in re.findall(r'if\s*\(([^\n]*_wcsicmp\(_fileName[^\n]*)\)\s*\n\s*determinedLang = (L_\w+);', filename):
        for value in re.findall(r'_wcsicmp\(_fileName, L"([^"]+)"\)',condition):
            print(f"    {{{literal(value.lower())}, {commands[lang]}}},")
    print("};")
    beginning = find_body(buffer, "LangType FileManager::detectLanguageFromTextBeginning(")
    for upstream, name in (("ShebangLangs","interpreters"),("languages","prefixes")):
        rows = re.search(r"FirstLineLanguages "+upstream+r"\[\w+\]\s*=\s*\{(.*?)\};", beginning, re.S)
        print(f"inline constexpr Detection {name}[] = {{")
        for text, lang in re.findall(r'\{\s*"([^"]+)",\s*(L_\w+)\s*\}',rows[1]):
            print(f"    {{{literal(text)}, {commands[lang]}}},")
        print("};")


if __name__ == "__main__":
    generate()
