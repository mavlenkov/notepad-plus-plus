#!/usr/bin/env bash
# Build a portable x86_64 package of the Notepad++ Linux preview from a clean git
# tree. Output (tarball + SHA-256) is written to linux-preview/work/packages/.
#
# Build-time system dependencies (ALT Workstation K 11.5 package names,
# verified against the local apt metadata):
#   git python3 bash gcc-c++ rustc make cmake pkg-config
#   qt6-base-devel        provides qmake-qt6 and the rcc resource compiler
#   qt6-5compat-devel     provides pkgconfig(Qt6Core5Compat) + qmake module
#   libgio-devel          provides pkgconfig(gio-unix-2.0) (which Requires gio-2.0)
# plus the test-only tools (Xvfb, kwin_wayland) when running tests/packaging.py.
# When the Qt6Core5Compat development headers are not installed system-wide,
# point NPP_QT_CORE5COMPAT_INCLUDE at a directory containing the module headers
# (with QTextCodec) and extend PKG_CONFIG_PATH accordingly; these are build
# machine inputs only and never end up in the package.
#
# Runtime system dependencies of the installed package:
#   qt6-base (Qt6Widgets/Qt6DBus), qt6-core5compat, glib2/libgio, libX11,
#   xdg-utils (standard application/terminal integration), plus optionally
#   PowerShell for the terminal commands that use it.
set -euo pipefail

here=$(cd -- "$(dirname -- "$0")" && pwd)
preview=$(dirname -- "$here")
repo=$(dirname -- "$preview")
out="$preview/work/packages"
mkdir -p -- "$out"

srcdir=${1:-$repo}
version=$(git -C "$srcdir" describe --tags --always --dirty 2>/dev/null || git -C "$srcdir" rev-parse --short HEAD)
name="notepad-plus-plus-linux-x86_64-$version"

scratch=$(mktemp -d -- "$out/build.XXXXXX")
trap 'rm -rf -- "$scratch"' EXIT

echo "== cloning clean tree from $srcdir at $version"
git clone -q --no-hardlinks "$srcdir" "$scratch/tree"
cd "$scratch/tree"
git checkout -q --recurse-submodules 2>/dev/null || true
# Verify tree cleanliness of the source: the clone carries only committed files.
if [[ ! -f linux-preview/run.sh ]]; then
	echo "clean tree lacks linux-preview/run.sh" >&2
	exit 1
fi

echo "== building editor, engines and plugin in the clean tree"
cd "$scratch/tree/linux-preview"
./run.sh --build-only

echo "== assembling package layout"
root="$scratch/package/$name"
lib="$root/lib/notepad-plus-plus"
mkdir -p -- "$lib/engines" "$lib/plugins/xmltools" "$lib/plugins/mimetools" "$lib/plugins/converter" "$lib/plugins/jsontools" "$lib/plugins/nppexport" "$lib/plugins/compareplus" "$root/bin" \
	"$root/share/applications" "$root/share/icons/hicolor" \
	"$root/share/doc/notepad-plus-plus" "$root/share/mime/packages"
work="$scratch/tree/linux-preview/work"
install -m 0755 "$work/npp-linux-preview" "$lib/npp-linux-preview"
install -m 0755 "$work/libpreview-window.so" "$lib/libpreview-window.so"
install -m 0755 "$work/engines/libScintillaEditBase.so.5" "$lib/engines/libScintillaEditBase.so.5"
ln -sfn libScintillaEditBase.so.5 "$lib/engines/libScintillaEditBase.so"
install -m 0755 "$work/engines/liblexilla.so" "$lib/engines/liblexilla.so"
install -m 0644 "$work/ui-languages.rcc" "$lib/ui-languages.rcc"
install -m 0644 "$work/api-dictionaries.rcc" "$lib/api-dictionaries.rcc"
# The Function List parser definitions ship verbatim with the package exactly
# like the original installer — the panel loads them next to the executable
# with no source tree needed, and the user profile copy overrides them.
mkdir -p -- "$lib/functionList"
for rule in "$scratch/tree/PowerEditor/installer/functionList/"*.xml; do
	install -m 0644 "$rule" "$lib/functionList/$(basename -- "$rule")"
done
install -m 0755 "$work/plugins/xmltools/xmltools.so" "$lib/plugins/xmltools/xmltools.so"
install -m 0644 "$scratch/tree/linux-preview/plugins/xmltools/LICENSE" "$lib/plugins/xmltools/LICENSE"
install -m 0755 "$work/plugins/mimetools/mimetools.so" "$lib/plugins/mimetools/mimetools.so"
install -m 0755 "$work/plugins/converter/converter.so" "$lib/plugins/converter/converter.so"
install -m 0755 "$work/plugins/jsontools/jsontools.so" "$lib/plugins/jsontools/jsontools.so"
install -m 0755 "$work/plugins/nppexport/nppexport.so" "$lib/plugins/nppexport/nppexport.so"
install -m 0755 "$work/plugins/compareplus/compareplus.so" "$lib/plugins/compareplus/compareplus.so"
ln -sfn "../lib/notepad-plus-plus/npp-linux-preview" "$root/bin/notepad-plus-plus"

# The application icon ships inside PowerEditor as a multi-size .ico with
# dedicated artwork per size (e.g. crisp N++ at 32px vs full chameleon at 256px).
# Extract all 32-bit layers into the freedesktop hicolor theme so desktops never
# downscale the detailed 256px image into small taskbar/menu slots.
python3 - "$scratch/tree/PowerEditor/src/icons/npp.ico" "$root/share/icons/hicolor" <<'PYEOF'
import os, struct, sys, zlib

def png_chunk(tag, payload):
    return struct.pack('>I', len(payload)) + tag + payload + struct.pack('>I', zlib.crc32(tag + payload) & 0xffffffff)

def dib32_to_png(chunk, width, height):
    hdr_size = struct.unpack_from('<I', chunk, 0)[0]
    bpp, compression = struct.unpack_from('<HI', chunk, 14)
    if hdr_size < 40 or bpp != 32 or compression != 0:
        return None
    row_bytes = width * 4
    px_offset = hdr_size
    if len(chunk) < px_offset + row_bytes * height:
        return None
    raw = bytearray()
    for y in range(height - 1, -1, -1):
        raw.append(0)
        start = px_offset + y * row_bytes
        row = chunk[start:start + row_bytes]
        for x in range(0, row_bytes, 4):
            b, g, r, a = row[x], row[x + 1], row[x + 2], row[x + 3]
            raw.extend((r, g, b, a))
    ihdr = struct.pack('>IIBBBBB', width, height, 8, 6, 0, 0, 0)
    return b'\x89PNG\r\n\x1a\n' + png_chunk(b'IHDR', ihdr) + png_chunk(b'IDAT', zlib.compress(bytes(raw), 9)) + png_chunk(b'IEND', b'')

data = open(sys.argv[1], 'rb').read()
out_root = sys.argv[2]
count = struct.unpack_from('<H', data, 4)[0]
extracted = {}
for i in range(count):
    w, h, _colors, _res, _planes, bpp, size, offset = struct.unpack_from('<BBBBHHII', data, 6 + i * 16)
    w = 256 if w == 0 else w
    h = 256 if h == 0 else h
    if w != h or bpp < 32:
        continue
    chunk = data[offset:offset + size]
    if chunk[:8] == b'\x89PNG\r\n\x1a\n':
        png = chunk
    else:
        png = dib32_to_png(chunk, w, h)
    if png is not None:
        extracted[w] = png

for expected in (16, 32, 48, 64, 128, 256):
    if expected not in extracted:
        raise SystemExit(f'missing {expected}x{expected} 32-bit layer in npp.ico')
    dst_dir = os.path.join(out_root, f'{expected}x{expected}', 'apps')
    os.makedirs(dst_dir, exist_ok=True)
    with open(os.path.join(dst_dir, 'notepad-plus-plus.png'), 'wb') as out:
        out.write(extracted[expected])
PYEOF

install -m 0644 "$scratch/tree/linux-preview/packaging/notepad-plus-plus.desktop" "$root/share/applications/notepad-plus-plus.desktop"
install -m 0644 "$scratch/tree/linux-preview/packaging/notepad-plus-plus.xml" "$root/share/mime/packages/notepad-plus-plus.xml" 2>/dev/null || true
install -m 0644 "$scratch/tree/linux-preview/plugins/xmltools/README.md" "$root/share/doc/notepad-plus-plus/XMLTOOLS.md"
install -m 0644 "$scratch/tree/LICENSE" "$root/share/doc/notepad-plus-plus/LICENSE" 2>/dev/null || true
install -m 0755 "$scratch/tree/linux-preview/packaging/install.sh" "$root/install.sh"
install -m 0755 "$scratch/tree/linux-preview/packaging/uninstall.sh" "$root/uninstall.sh"
install -m 0644 "$scratch/tree/linux-preview/packaging/INSTALL.md" "$root/share/doc/notepad-plus-plus/INSTALL.md"

# No build-machine paths may leak into runtime resources.
if grep -rIl --exclude='*.so' --exclude='npp-linux-preview' "$scratch" "$root" 2>/dev/null | grep -v '^$'; then
	echo "package contains references to the build directory" >&2
	exit 1
fi

echo "== packing"
# Package permissions must not depend on the builder account or umask:
# directories 0755, executables keep their x bit, everything else 0644,
# owner root:root inside the archive.
find "$scratch/package" -type d -exec chmod 0755 {} +
find "$scratch/package" -type f ! -perm -0100 -exec chmod 0644 {} +
find "$scratch/package" -type f -perm -0100 -exec chmod 0755 {} +
cd "$scratch/package"

# The archive is packed into a unique stage inside scratch (which lives in $out,
# so the final hard-link stays on one filesystem), then handed to the single
# publication protocol: see packaging/publish-package.sh for the contract that
# keeps readers, concurrent builders and interrupted predecessors consistent.
stage="$scratch/incomplete.tar.xz"
tar --owner=0 --group=0 --numeric-owner --sort=name -cJf "$stage" "$name"
"$here/publish-package.sh" "$stage" "$out" "$name"
cat "$out/$name.tar.xz.sha256"
echo "PACKAGE: $out/$name.tar.xz"
