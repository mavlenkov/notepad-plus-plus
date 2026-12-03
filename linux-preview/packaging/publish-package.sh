#!/usr/bin/env bash
# Single publication protocol for the portable-package pair, shared by the real
# builder and the regression tests. Usage:
#   publish-package.sh <completed-stage.tar.xz> <out-dir> <artifact-name>
# where the final artifact is <out-dir>/<artifact-name>.tar.xz next to its
# <artifact-name>.tar.xz.sha256.
#
# Contract (one critical section per out-dir, serialized by flock):
#   * a reader only ever sees either nothing or a complete pair — the archive
#     appears through one atomic hard-link of an already complete stage, the
#     checksum strictly after it, so a .sha256 implies a complete archive;
#   * an existing final archive is trusted only after a FULL decompress test —
#     never is a checksum issued for unverified bytes (a legacy writer killed
#     mid-stream used to leave partial bytes straight in the final name);
#   * a complete existing archive is adopted, never overwritten, and its
#     missing checksum is healed from the verified bytes;
#   * partial or foreign debris is not destroyed: it is renamed aside to a
#     hidden unique name, then the own completed stage is published;
#   * an existing checksum that contradicts a valid existing archive is
#     corruption evidence: loud error, nothing overwritten;
#   * an orphan checksum without its archive is debris as well.
set -euo pipefail

stage=$1
out=$2
name=$3
final="$out/$name.tar.xz"
checksum="$final.sha256"

[[ -s $stage ]] || { echo "publish: stage $stage missing or empty" >&2; exit 1; }
mkdir -p -- "$out"

exec 9>"$out/.publish.lock"
flock 9

quarantine() {
    # Move debris aside inside the same directory, hidden and unique — never deleted.
    local victim=$1 aside
    aside=$(mktemp -u -- "$out/.invalid.XXXXXX")
    mv -- "$victim" "$aside"
    echo "publish: quarantined invalid leftover $(basename -- "$victim") -> $(basename -- "$aside")"
}

publish_checksum() {
    # The checksum is computed from the validated final bytes and published
    # atomically; an existing one must agree or everything stops loudly.
    local sums staged
    sums=$(cd -- "$out" && sha256sum -- "$name.tar.xz")
    if [[ -f $checksum ]]; then
        if [[ $(cat -- "$checksum") != "$sums" ]]; then
            echo "publish: existing checksum contradicts the validated archive; refusing to overwrite" >&2
            exit 1
        fi
        return
    fi
    staged=$(mktemp -- "$out/.sumstage.XXXXXX")
    printf '%s\n' "$sums" > "$staged"
    chmod 0644 -- "$staged"  # mktemp is 0600; the pair must stay world-readable like the archive
    if ln -- "$staged" "$checksum" 2>/dev/null; then
        rm -f -- "$staged"
    else
        rm -f -- "$staged"
        [[ $(cat -- "$checksum") == "$sums" ]] || {
            echo "publish: concurrent checksum contradicts the validated archive" >&2
            exit 1
        }
    fi
}

if [[ -f $final ]]; then
    if tar -tJf "$final" >/dev/null 2>&1; then
        echo "publish: complete archive $name.tar.xz already present; adopting it without overwriting"
        publish_checksum
        exit 0
    fi
    quarantine "$final"
    [[ -f $checksum ]] && quarantine "$checksum"
elif [[ -f $checksum ]]; then
    quarantine "$checksum"
fi

ln -- "$stage" "$final"
echo "publish: published $name.tar.xz"
publish_checksum
