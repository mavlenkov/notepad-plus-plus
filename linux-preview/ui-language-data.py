"""Package Notepad++ nativeLang XML by its original command, control and message IDs."""
import fcntl
import json
from pathlib import Path
import re
import subprocess
import xml.etree.ElementTree as ET

preview = Path(__file__).resolve().parent
upstream = preview.parent / "PowerEditor"


def language_codes():
    source = (upstream / "src/Parameters.cpp").read_text(encoding="utf-8-sig")
    body = source.split("NppParameters::getLocPathFromStr(", 1)[1].split("\n}", 1)[0]
    codes = {}
    for condition, filename in re.findall(r'if\s*\(([^)]+)\)\s*return L"([^"]+)\.xml";', body):
        for code in re.findall(r'localizationCode\s*==\s*L"([^"]+)"', condition):
            codes[code.lower()] = filename
    if codes.get("en") != "english" or codes.get("ru") != "russian":
        raise ValueError("Cannot extract the Notepad++ language codes")
    return codes


def native_language(path):
    # NppXml::loadFileNativeLang keeps line breaks and tabs inside attributes.
    # ElementTree normalizes literal whitespace, but preserves character references.
    def preserve_whitespace(match):
        if match[1] is None:
            return match[0]  # XML comment
        value = match[3].replace(b"\r\n", b"\n").replace(b"\r", b"\n")
        return match[1] + match[2] + value.replace(b"\n", b"&#10;").replace(b"\t", b"&#9;") + match[2]

    xml = re.sub(rb"""<!--.*?-->|(=\s*)(["'])(.*?)\2""", preserve_whitespace, path.read_bytes(), flags=re.S)
    return ET.fromstring(xml).find("Native-Langue")


def catalog(root):
    data = {}

    def put(key, value):
        if value:
            data[key] = value

    for section, attr in (("Entries", "menuId"), ("SubEntries", "subMenuId"), ("Commands", "id"), ("TabBar", "CMDID")):
        path = "Menu/TabBar" if section == "TabBar" else "Menu/Main/" + section
        for item in root.findall(path + "/Item"):
            if not item.get(attr):
                continue
            key = f"menu/{section}/{item.get(attr)}"
            put(key, item.get("name"))
            put(key + "/alternativeName", item.get("alternativeName"))

    def read_dialog(node, section):
        for key, value in node.attrib.items():
            put(f"dialog/{section}/@{key}", value)
        for child in node:
            if child.tag == "Item" and child.get("id"):
                put(f"dialog/{section}/{child.get('id')}", child.get("name"))
            elif child.tag == "Menu":
                for item in child.iter("Item"):
                    put(f"dialog/{section}/{item.get('id')}", item.get("name"))
            elif child.tag == "ComboBox" and child.get("id"):
                for index, element in enumerate(child.findall("Element")):
                    put(f"dialog/{section}/{child.get('id')}/{index}", element.get("name"))
            else:
                read_dialog(child, section + "/" + child.tag)

    for node in root.findall("Dialog/*"):
        read_dialog(node, node.tag)
    for section in ("ClipboardHistory", "DocList", "WindowsDlg", "FolderAsWorkspace", "ProjectManager", "DocumentMap", "FunctionList", "AsciiInsertion"):
        for node in root.findall(section + "/*"):
            put(f"panel/{section}/{node.tag}", node.get("name"))
            if node.tag == "Menu":
                read_dialog(node, section + "/Menu")
        if section == "ProjectManager":
            entries = root.find("ProjectManager/Menus/Entries")
            if entries is not None:
                for item in entries.findall("Item"):
                    put(f"panel/ProjectManager/Entries/{item.get('id')}", item.get("name"))
            for menu in root.findall("ProjectManager/Menus/*"):
                if menu.tag == "Entries":
                    continue
                for item in menu.findall("Item"):
                    put(f"panel/ProjectManager/{menu.tag}/{item.get('id')}", item.get("name"))
    for node in root.findall("MiscStrings/*"):
        put("misc/" + node.tag, node.get("value"))
    for node in root.findall("MessageBox/*"):
        for key, value in node.attrib.items():
            put(f"message/{node.tag}/{key}", value)
    return data


def write_json(path, data):
    path.write_text(json.dumps(data, ensure_ascii=False, separators=(",", ":")), encoding="utf-8")


def port_strings(language):
    extra = preview / "translations" / (language + ".json")
    if not extra.is_file():
        return {}
    result = {}
    for identifier, value in json.loads(extra.read_text(encoding="utf-8")).items():
        if not isinstance(value, str) or not value:
            raise ValueError(f"Invalid translation {identifier} in {extra}")
        key = identifier if identifier.startswith("message/") else "port/" + identifier
        result[key] = value
    return result


def generate(output):
    source = (upstream / "src/localizationString.h").read_text(encoding="utf-8-sig")
    names = {filename: name for name, filename in re.findall(r'\{\s*L"([^"]+)",\s*L"([^"]+)\.xml"\s*\}', source)}
    resource = ET.Element("RCC")
    entries = ET.SubElement(resource, "qresource", prefix="/npp/languages")
    languages = {}
    codes = language_codes()
    output.mkdir(exist_ok=True, parents=True)
    directory = upstream / "installer/nativeLang"
    english = port_strings("english") | catalog(native_language(directory / "english.xml"))
    placeholders = re.compile(r"\$[A-Z][A-Z0-9_]*\$|%[1-9][0-9]?")
    expected_tokens = {key: set(placeholders.findall(value)) for key, value in english.items() if placeholders.search(value)}
    for path in sorted(directory.glob("*.xml")):
        root = native_language(path)
        if root is None:
            raise ValueError(f"Missing Native-Langue in {path}")
        key = path.stem
        languages[key] = {"name": names.get(key, root.attrib["name"]), "rtl": root.get("RTL") == "yes",
                          "locale": next((tag for tag, value in codes.items() if value == key), "")}
        # The project's supplements fill missing messages. Prefer nativeLang when it supplies one.
        data = port_strings(key) | catalog(root)
        # Some upstream translations break the tokens used for counts and user input.
        # Omitting just this entry lets the normal English fallback format it correctly.
        for identifier, expected in expected_tokens.items():
            if identifier in data and set(placeholders.findall(data[identifier])) != expected:
                del data[identifier]
        write_json(output / (key + ".json"), data)
        ET.SubElement(entries, "file").text = key + ".json"
    write_json(output / "languages.json", {"languages": languages, "codes": codes})
    ET.SubElement(entries, "file").text = "languages.json"
    ET.ElementTree(resource).write(output / "ui-languages.qrc", encoding="utf-8")


def build():
    work = preview / "work"
    work.mkdir(exist_ok=True)
    directory = upstream / "installer/nativeLang"
    translations = preview / "translations"
    inputs = [Path(__file__), upstream / "src/Parameters.cpp", upstream / "src/localizationString.h",
              directory, *directory.glob("*.xml"), translations, *translations.glob("*.json")]
    pack = work / "ui-languages.rcc"
    with (work / "ui-languages.lock").open("a") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        if pack.is_file() and pack.stat().st_size and all(path.stat().st_mtime_ns <= pack.stat().st_mtime_ns for path in inputs):
            return
        output = work / "ui-languages"
        generate(output)
        libexec = subprocess.check_output(["pkg-config", "--variable=libexecdir", "Qt6Core"], text=True).strip()
        pending = pack.with_suffix(".rcc.new")
        subprocess.run([Path(libexec) / "rcc", "--binary", output / "ui-languages.qrc", "-o", pending], check=True)
        pending.replace(pack)


if __name__ == "__main__":
    build()
