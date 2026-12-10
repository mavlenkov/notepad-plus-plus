#!/usr/bin/env bash
# Remove exactly the files recorded by install.sh in the package manifest.
# User settings, sessions, backups and projects under ~/.config/notepad-plus-plus
# are never removed, and neither is any file that does not belong to the package
# payload: foreign files in a shared prefix are outside the manifest by design.
# Shared freedesktop caches are regenerated, never deleted.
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

target="$destdir$prefix"
list="$target/lib/notepad-plus-plus/install-manifest.txt"
if [[ ! -f "$list" ]]; then
	echo "no install manifest at $list - nothing to remove" >&2
	exit 1
fi

# Entries are relative paths recorded at install time; only paths inside the
# package's own footprint are accepted, everything else is skipped.
while read -r entry; do
	case "$entry" in
		lib/notepad-plus-plus/*|bin/notepad-plus-plus|share/applications/notepad-plus-plus.desktop|share/icons/hicolor/*/apps/notepad-plus-plus.png|share/mime/packages/notepad-plus-plus.xml|share/doc/notepad-plus-plus/*)
			rm -f -- "$target/$entry";;
	esac
done < "$list"

# Drop only directories owned by this installation and only when empty.
for dir in lib/notepad-plus-plus/plugins/xmltools lib/notepad-plus-plus/plugins/mimetools lib/notepad-plus-plus/plugins/converter lib/notepad-plus-plus/plugins/jsontools lib/notepad-plus-plus/plugins/nppexport lib/notepad-plus-plus/plugins/compareplus lib/notepad-plus-plus/plugins lib/notepad-plus-plus/engines lib/notepad-plus-plus share/doc/notepad-plus-plus; do
	rmdir -- "$target/$dir" 2>/dev/null || true
done

# Shared caches are regenerated to drop our entries; the cache files themselves
# belong to the prefix, not to this package.
if command -v update-desktop-database >/dev/null && [[ -d "$target/share/applications" ]]; then
	update-desktop-database "$target/share/applications" 2>/dev/null || true
fi
if command -v update-mime-database >/dev/null && [[ -d "$target/share/mime" ]]; then
	update-mime-database "$target/share/mime" 2>/dev/null || true
fi
if command -v gtk-update-icon-cache >/dev/null && [[ -d "$target/share/icons/hicolor" ]]; then
	gtk-update-icon-cache -q "$target/share/icons/hicolor" 2>/dev/null || true
fi
echo "Removed installed files. User settings and sessions in ~/.config/notepad-plus-plus were kept."
