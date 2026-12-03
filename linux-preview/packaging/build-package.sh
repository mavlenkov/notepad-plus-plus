#!/usr/bin/env bash
# Build a portable x86_64 package of the Notepad++ Linux preview from a clean git
# tree. Output (tarball + SHA-256) is written to linux-preview/work/packages/.
#
# Build-time system dependencies (ALT Workstation K 11.5 package names,
# verified against the local apt metadata):
#   git python3 bash gcc-c++ rustc make cmake pkg-config
#   qt6-base-devel        provides qmake-qt6 and the rcc resource compiler
#   qt6-5compat-devel     provides pkgconfig(Qt6Core5Compat) + qmake module
#   libgio-devel          provides pkgconfig(gio-2.0)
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
mkdir -p -- "$lib/engines" "$lib/plugins/xmltools" "$root/bin" \
	"$root/share/applications" "$root/share/icons/hicolor/256x256/apps" \
	"$root/share/doc/notepad-plus-plus" "$root/share/mime/packages"
work="$scratch/tree/linux-preview/work"
install -m 0755 "$work/npp-linux-preview" "$lib/npp-linux-preview"
install -m 0755 "$work/libpreview-window.so" "$lib/libpreview-window.so"
install -m 0755 "$work/engines/libScintillaEditBase.so.5" "$lib/engines/libScintillaEditBase.so.5"
ln -sfn libScintillaEditBase.so.5 "$lib/engines/libScintillaEditBase.so"
install -m 0755 "$work/engines/liblexilla.so" "$lib/engines/liblexilla.so"
install -m 0644 "$work/ui-languages.rcc" "$lib/ui-languages.rcc"
install -m 0644 "$work/api-dictionaries.rcc" "$lib/api-dictionaries.rcc"
install -m 0755 "$work/plugins/xmltools/xmltools.so" "$lib/plugins/xmltools/xmltools.so"
install -m 0644 "$scratch/tree/linux-preview/plugins/xmltools/LICENSE" "$lib/plugins/xmltools/LICENSE"
ln -sfn "../lib/notepad-plus-plus/npp-linux-preview" "$root/bin/notepad-plus-plus"

# The application icon ships inside PowerEditor as a multi-size .ico; the 256px
# image is a PNG stream, extract it for the freedesktop theme.
python3 - "$scratch/tree/PowerEditor/src/icons/npp.ico" "$root/share/icons/hicolor/256x256/apps/notepad-plus-plus.png" <<'PYEOF'
import struct, sys
data = open(sys.argv[1], 'rb').read()
count = struct.unpack('<H', data[4:6])[0]
best = None
for i in range(count):
    e = data[6+i*16:6+i*16+16]
    size, offset = struct.unpack('<I', e[8:12])[0], struct.unpack('<I', e[12:16])[0]
    width = e[0] or 256
    if data[offset:offset+4] == b'\x89PNG' and (best is None or width > best[0]):
        best = (width, offset, size)
if best is None:
    raise SystemExit('no PNG image inside npp.ico')
with open(sys.argv[2], 'wb') as out:
    out.write(data[best[1]:best[1]+best[2]])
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

# Publication contract for concurrent builders and readers of one version:
# the archive is packed under a unique staging name inside the same directory
# (never matching the artifact glob), then hard-linked into the final name —
# link() is atomic and fails when the final name exists, so a finished pair is
# never clobbered and a reader can only ever see a complete archive. The
# checksum is computed from the PUBLISHED bytes and appears strictly after the
# archive, so a .sha256 presence implies the complete pair. An interrupted
# builder leaves at worst the archive without its checksum — not a damaged
# artifact, and a later builder heals the pair from the published bytes;
# previous versions keep their own names and are never touched.
# scratch lives inside $out (see mktemp above), so the staging names are unique
# per builder by construction and on the same filesystem for the atomic link.
stage="$scratch/incomplete.tar.xz"
tar --owner=0 --group=0 --numeric-owner --sort=name -cJf "$stage" "$name"
if ln -- "$stage" "$out/$name.tar.xz" 2>/dev/null; then
    echo "published $name.tar.xz"
else
    echo "artifact $name.tar.xz already published by a concurrent builder; reusing it"
fi
# The checksum file names the tarball relatively so `sha256sum -c` works
# after the pair is copied elsewhere.
sums=$(cd -- "$out" && sha256sum "$name.tar.xz")
if [[ -f $out/$name.tar.xz.sha256 ]]; then
    existing=$(cat "$out/$name.tar.xz.sha256")
    [[ $existing == "$sums" ]] || { echo "existing checksum mismatches the published archive" >&2; exit 1; }
else
    sumstage="$scratch/incomplete.sha256"
    printf '%s\n' "$sums" > "$sumstage"
    ln -- "$sumstage" "$out/$name.tar.xz.sha256" 2>/dev/null || {
        existing=$(cat "$out/$name.tar.xz.sha256")
        [[ $existing == "$sums" ]] || { echo "concurrent checksum mismatches" >&2; exit 1; }
    }
fi
cat "$out/$name.tar.xz.sha256"
echo "PACKAGE: $out/$name.tar.xz"
