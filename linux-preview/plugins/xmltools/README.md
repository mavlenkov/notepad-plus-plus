# XML Tools pilot plugin (Linux preview)

Experimental proof that parts of the real **XML Tools 3.1.1.13** plugin
(<https://github.com/morbac/xmltools>, GPL v3) run inside the native Linux preview.
This is NOT a reimplementation: the formatting/path engines are the unmodified
upstream QuickXml sources, byte-identical copies vendored in `quickxml/`
(`XmlParser.{h,cpp}`, `XmlFormater.{h,cpp}`) with a single documented portability
line in `XmlFormater.cpp` (resolving the `std::tolower` overload set, which MSVC
accepts as-is). The clone used for verification is kept out of the tree at
`linux-preview/work/xmltools-src` (tag 3.1.1.13).

## What genuinely runs upstream code

| Command | Upstream code path | Notes |
|---|---|---|
| Pretty print (`Ctrl+Alt+Shift+B`) | `sciDocPrettyPrintQuickXml` logic over `QuickXml::XmlFormater::prettyPrint()` | options fixed at upstream defaults; indent chars/EOL follow the editor document |
| Pretty print - indent attributes (`Ctrl+Alt+Shift+A`) | same, `indentAttributes = true` | upstream moves only the 2nd+ attribute of a tag onto its own line |
| Linearize XML (`Ctrl+Alt+Shift+L`) | `sciDocLinearizeQuickXml` logic over `XmlFormater::linearize()` | keeps the document trailing newline, like upstream |
| Current XML Path | `XmlFormater::currentPath()` with `XPATH_MODE_WITHNAMESPACE` | display is adapted: message box instead of the upstream dialog |

## What is adapted, not upstream

- **Check XML syntax now**: upstream validates with MSXML (Windows-only COM). The pilot
  checks tag balance over the upstream QuickXml tokenizer (`XmlParser::parseNext`) and
  reports the first mismatch with a byte position. No DTD/XSD validation.
- **Text replacement**: upstream uses `SCI_SETTEXT` (not undoable per-line). The pilot
  replaces the document as one undoable target replacement, so a single Undo reverts
  any formatting command.
- Menu glue and the plugin host (`plugin-api.h`, `window.cpp`) are pilot-specific.

## Not supported (and why)

Validate now, XPath evaluation, XSL transformation — all MSXML-based upstream;
Escape/Unescape selection, Comment/Uncomment, tag auto-close, error navigation,
options dialog — not part of the minimal pilot set. Windows DLLs cannot be loaded:
the upstream binary is an MFC/x64 DLL using Win32 `SendMessage` against Scintilla
HWNDs plus MSXML COM, none of which exist here.

## Reproducing

```sh
cd linux-preview
./run.sh --build-only      # builds editor + work/plugins/xmltools/xmltools.so
python3 -B tests/xmltools.py   # full regression on a private X11 display
```

Manual check: `printf '<a x="1" y="2"><b>hi</b></a>' > /tmp/t.xml`, start
`./run.sh -nosession /tmp/t.xml`, then use **Plugins → XML Tools**. Plugins load
from `<binary>/plugins/<name>/<name>.so` and from the user config plugins
directory (`$XDG_CONFIG_HOME/notepad-plus-plus/linux-preview/plugins/`).
