#!/usr/bin/env bash
# Install the Notepad++ Linux preview into a user prefix (default ~/.local).
# Usage: ./install.sh [--prefix DIR] [--destdir DIR]
#
# Safety rules:
# - The install manifest lists ONLY the package's own payload, never other
#   files already present in a shared prefix.
# - Before copying anything, every collision path is checked: a pre-existing
#   file that differs from the payload and is not part of a previous install
#   of this package (per its manifest) is foreign - the installation aborts
#   with the list of conflicts BEFORE any file is touched, so a partial
#   install never happens. Foreign data is never overwritten silently.
# - Pre-existing directories keep their permissions; only directories created
#   by this installer are normalized to 0755 and only the package's own files
#   get fixed modes (0755 executables, 0644 everything else) regardless of umask.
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
manifest_rel="lib/notepad-plus-plus/install-manifest.txt"
old_manifest="$target/$manifest_rel"

# Payload: the package's own files, relative to the prefix.
payload=$(cd -- "$here" && find lib bin share \( -type f -o -type l \) 2>/dev/null | LC_ALL=C sort)

# Phase 1: collision check. Nothing is modified in this phase.
conflicts=""
while read -r entry; do
	dst="$target/$entry"
	[[ -e "$dst" && ! -L "$dst" ]] || continue
	if cmp -s -- "$here/$entry" "$dst" 2>/dev/null; then
		continue  # identical content: reinstall of the same file
	fi
	if [[ -f "$old_manifest" ]] && grep -qxF "$entry" "$old_manifest"; then
		continue  # our own file from a previous install/upgrade
	fi
	conflicts="$conflicts$entry
"
done <<< "$payload"
if [[ -n "$conflicts" ]]; then
	printf 'Refusing to install: foreign files occupy package paths (not overwritten):\n%s' "$conflicts" >&2
	printf 'Move them aside or remove the previous installation first. No files were modified.\n' >&2
	exit 1
fi

# Phase 2: copy. Directories the installer creates are normalized to 0755;
# pre-existing directories are left exactly as they are.
created_dirs=""
ensure_dir() {
	local dir=$1 missing=""
	[[ -d "$dir" ]] && return 0
	local parent=$dir
	while [[ ! -d "$parent" ]]; do
		missing="$parent $missing"
		parent=$(dirname -- "$parent")
	done
	mkdir -p -- "$dir"
	local d
	for d in $missing; do
		[[ " $created_dirs " == *" $d "* ]] || { chmod 0755 -- "$d"; created_dirs="$created_dirs $d"; }
	done
}

while read -r entry; do
	src="$here/$entry"
	dst="$target/$entry"
	ensure_dir "$(dirname -- "$dst")"
	if [[ -L "$src" ]]; then
		rm -f -- "$dst"
		cp -a -- "$src" "$dst"
	elif [[ -x "$src" ]]; then
		install -m 0755 -- "$src" "$dst"
	else
		install -m 0644 -- "$src" "$dst"
	fi
done <<< "$payload"

# The manifest lists exactly the payload of this package - nothing else.
ensure_dir "$target/lib/notepad-plus-plus"
printf '%s\n%s\n' "$payload" "$manifest_rel" > "$target/$manifest_rel"
chmod 0644 -- "$target/$manifest_rel"

if command -v update-desktop-database >/dev/null && [[ -d "$target/share/applications" ]]; then
	update-desktop-database "$target/share/applications" 2>/dev/null || true
fi
if command -v update-mime-database >/dev/null && [[ -d "$target/share/mime" ]]; then
	update-mime-database "$target/share/mime" 2>/dev/null || true
fi
if command -v gtk-update-icon-cache >/dev/null && [[ -d "$target/share/icons/hicolor" ]]; then
	gtk-update-icon-cache -q "$target/share/icons/hicolor" 2>/dev/null || true
fi

echo "Installed to $target"
echo "Run: $target/bin/notepad-plus-plus  (or add $target/bin to PATH)"
