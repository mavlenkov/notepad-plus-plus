#!/usr/bin/env bash
# Install the Notepad++ Linux preview into a user prefix (default ~/.local).
# Usage: ./install.sh [--prefix DIR] [--destdir DIR]
# Only files are copied; user settings and sessions are never touched.
set -euo pipefail

prefix="$HOME/.local"
destdir=""
while [[ $# -gt 0 ]]; do
	case "$1" in
		--prefix) prefix=$2; shift 2;;
		--destdir) destdir=$2; shift 2;;
		*) echo "unknown option: $1" >&2; exit 1;;
	esac
done

here=$(cd -- "$(dirname -- "$0")" && pwd)
target="$destdir$prefix"

copy_tree() {
	local src=$1 dst=$2
	(cd -- "$src" && find . -type f -o -type l) | while read -r entry; do
		entry=${entry#./}
		mkdir -p -- "$dst/$(dirname -- "$entry")"
		cp -a --remove-destination -- "$src/$entry" "$dst/$entry"
	done
}

copy_tree "$here/lib" "$target/lib"
copy_tree "$here/bin" "$target/bin"
copy_tree "$here/share" "$target/share"

# Record the exact file list for a safe uninstall.
list="$target/lib/notepad-plus-plus/install-manifest.txt"
(cd -- "$target" && find lib bin share/applications share/icons share/mime share/doc -type f -o -type l 2>/dev/null | sort) > "$list"

if command -v update-desktop-database >/dev/null && [[ -d "$target/share/applications" ]]; then
	update-desktop-database "$target/share/applications" 2>/dev/null || true
fi
if command -v gtk-update-icon-cache >/dev/null; then
	gtk-update-icon-cache -q "$target/share/icons/hicolor" 2>/dev/null || true
fi

echo "Installed to $target"
echo "Run: $target/bin/notepad-plus-plus  (or add $target/bin to PATH)"
