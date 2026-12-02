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
| Pretty print (`Ctrl+Alt+Shift+B`) | `sciDocPrettyPrintQuickXml` logic over `QuickXml::XmlFormater::prettyPrint()` | Config.h defaults (ppAutoclose=true, maxIndentLevel=0, ensureConformity); indent chars/EOL follow the editor document |
| Pretty print - indent attributes (`Ctrl+Alt+Shift+A`) | same, `indentAttributes = true` | upstream moves only the 2nd+ attribute of a tag onto its own aligned line |
| Linearize (`Ctrl+Alt+Shift+L`) | `sciDocLinearizeQuickXml` logic over `XmlFormater::linearize()` | same option set as upstream's linearize handler; keeps the document trailing newline |
| Current XML Path | `XmlFormater::currentPath()` with `XPATH_MODE_WITHNAMESPACE` | display is adapted: message box instead of the upstream dialog |

## What is adapted, not upstream

- **Check XML syntax now**: upstream validates with MSXML (Windows-only COM). The pilot
  parses with QXmlStreamReader plus the single-root document rule and reports the error
  with line and column. Verified: multiple roots, duplicate attributes and raw `&` are
  rejected; namespaced cyrillic XML passes. No DTD/XSD validation.
- **Text replacement**: upstream `SetWorkText` uses `SCI_SETTEXT`/`SCI_REPLACESEL`. The
  pilot replaces the same byte range as one undoable target replacement, so a single
  Undo reverts any formatting command.
- Formatting scope follows `ScintillaDoc::GetWorkText`: a non-empty selection is
  formatted in place (prefix/suffix bytes untouched), otherwise the whole document.
- Menu order and entry names mirror `nppMenu.cpp` ("Check XML syntax now" first,
  the entry is "Linearize"); shortcuts are the upstream Ctrl+Alt+Shift+letter.
- The upstream license text (GPL v3) ships in `LICENSE` next to this file.
- Menu glue and the plugin host (`plugin-api.h`, `window.cpp`) are pilot-specific.

## Agreed scope for the first release

The user-approved plugin compatibility boundary for the first release is exactly
one standard command: **Pretty print** (`Ctrl+Alt+Shift+B`) of the real XML Tools.
It is covered by the installed-package acceptance (`tests/packaging.py`,
stage `packaging-pretty`) on X11 and on headless KWin Wayland: shortcut dispatch,
whole-document output matching the upstream QuickXml engine byte for byte,
selection scoped strictly to the selected fragment, single-step Undo, disk bytes
untouched until Save, saved bytes equal to the reference with BOM/CRLF preserved.
The other already-working commands above (indent attributes, Linearize, Current
XML Path, Check XML syntax) stay supported as a bonus, but are not required.

Out of scope for the first release: a general Win32 DLL plugin ABI, XSD/DTD
validation, XPath evaluation, XSL transformation, and every remaining unsupported
command.

## Not supported (and why)

Validate now, XPath evaluation, XSL transformation — all MSXML-based upstream;
Escape/Unescape selection, Comment/Uncomment, tag auto-close, error navigation,
options dialog — outside the first-release boundary. Windows DLLs cannot be
loaded: the upstream binary is an MFC/x64 DLL using Win32 `SendMessage` against
Scintilla HWNDs plus MSXML COM, none of which exist here.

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
