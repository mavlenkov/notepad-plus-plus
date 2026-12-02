#!/usr/bin/env bash
# Remove exactly the files recorded by install.sh. User settings, sessions,
# backups and projects under ~/.config/notepad-plus-plus are never removed.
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

while read -r entry; do
	case "$entry" in
		lib/notepad-plus-plus/*|bin/notepad-plus-plus|share/applications/notepad-plus-plus.desktop|share/icons/hicolor/*/apps/notepad-plus-plus.png|share/mime/packages/notepad-plus-plus.xml|share/doc/notepad-plus-plus/*)
			rm -f -- "$target/$entry";;
	esac
done < "$list"

# Drop only directories owned by this installation, never user content.
rmdir -p --ignore-fail-on-non-empty "$target/lib/notepad-plus-plus/engines" 2>/dev/null || true
for dir in lib/notepad-plus-plus/plugins/xmltools lib/notepad-plus-plus/plugins lib/notepad-plus-plus share/doc/notepad-plus-plus; do
	rmdir -- "$target/$dir" 2>/dev/null || true
done
# Regenerated caches are part of the installation footprint.
rm -f -- "$target/share/applications/mimeinfo.cache" "$target/share/icons/hicolor/icon-theme.cache"
if command -v update-desktop-database >/dev/null; then
	update-desktop-database "$target/share/applications" 2>/dev/null || true
fi
echo "Removed installed files. User settings and sessions in ~/.config/notepad-plus-plus were kept."
