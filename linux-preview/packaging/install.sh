#!/usr/bin/env bash
# Install the Notepad++ Linux preview into a user prefix (default ~/.local).
# Usage: ./install.sh [--prefix DIR] [--destdir DIR]
#
# Safety rules:
# - The install manifest lists ONLY the package's own payload, never other
#   files already present in a shared prefix.
# - Nothing is modified before the whole preflight passes. Preflight rejects:
#   * any pre-existing file, symlink (valid or dangling) or directory at an
#     exact payload path, unless it belongs to a previous install of this
#     package per its manifest. Content equality proves nothing: a foreign
#     file with identical bytes is still foreign and stays untouched;
#   * any obstruction at a payload directory position (a regular file or
#     symlink where a directory must be created), at any ancestor level.
#   Rejection lists every conflict and the prefix is left exactly as it was.
# - Reinstalling or upgrading this package over its own previous files is
#   fine: those paths are in the recorded manifest.
# - Pre-existing directories keep their permissions; only directories created
#   by this installer are normalized to 0755. Paths with spaces and cyrillic
#   are handled everywhere.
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

# Phase 1: preflight. Nothing is modified in this phase.
conflicts=""
while read -r entry; do
	dst="$target/$entry"
	# Every ancestor directory of the payload entry must be absent or a real
	# directory. A file or symlink in the way is an obstruction.
	rel=$(dirname -- "$entry")
	chain=()
	while [[ "$rel" != "." ]]; do
		chain+=("$rel")
		rel=$(dirname -- "$rel")
	done
	for ((i=${#chain[@]}-1; i>=0; i--)); do
		ancestor="$target/${chain[i]}"
		if [[ -e "$ancestor" && ! -d "$ancestor" || -L "$ancestor" && ! -d "$ancestor" ]]; then
			conflicts="$conflicts${chain[i]}/ (занято файлом или ссылкой, нужен каталог)
"
			break
		fi
	done
	# The payload path itself: any pre-existing object that is not ours is foreign.
	if [[ -e "$dst" || -L "$dst" ]]; then
		if [[ -f "$old_manifest" ]] && grep -qxF "$entry" "$old_manifest" && [[ ! -d "$dst" ]]; then
			: # our own file from a previous install/upgrade
		else
			conflicts="$conflicts$entry
"
		fi
	fi
done <<< "$payload
$manifest_rel"
if [[ -n "$conflicts" ]]; then
	printf 'Refusing to install: foreign files occupy package paths (not overwritten):\n%s' "$conflicts" >&2
	printf 'Move them aside or remove the previous installation first. No files were modified.\n' >&2
	exit 1
fi

# Phase 2: copy. Directories the installer creates are normalized to 0755;
# pre-existing directories are left exactly as they are.
ensure_dir() {
	local dir=$1
	[[ -d "$dir" ]] && return 0
	local -a missing=()
	local d=$dir
	while [[ ! -d "$d" ]]; do
		missing+=("$d")
		d=$(dirname -- "$d")
	done
	mkdir -p -- "$dir"
	local i
	for ((i=0; i<${#missing[@]}; i++)); do
		chmod 0755 -- "${missing[i]}"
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
