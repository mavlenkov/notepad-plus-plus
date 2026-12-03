#!/usr/bin/env bash
# Build the ALT p11 x86_64 RPM of the Notepad++ Linux preview from a verified
# portable tarball — the payload bytes are exactly the proven ones, nothing is
# recompiled. rpmbuild comes from the private toolchain fetched by
# fetch-rpmbuild.sh (never installed on the host); the merge into the system
# layout happens inside a bubblewrap overlay, so the host /usr is untouched.
#
# Usage: build-rpm.sh <portable.tar.xz> <toolchain-root> [outdir]
# The artifact is published under <outdir>/rpm/ (default: work/packages/rpm)
# through the same atomic no-clobber link discipline as the portable pair.
#
# Integrity contract, same spirit as publish-package.sh:
#  - rpmbuild reads only an immutable PRIVATE COPY of the input tarball, staged
#    once at the start; the copy is verified by the recorded name and digest of
#    the sha256 sidecar plus a full decompression check — whatever the public
#    path does afterwards cannot change what gets packaged, and inconsistent
#    input never yields a successful result or a new package;
#  - every decision about the final artifact name — reuse, quarantine, foreign
#    refusal, publication — is taken under the same .publish.lock against one
#    consistent state; only the expensive rpmbuild itself runs outside the lock;
#  - an existing file at the final name is trusted only when rpm -K validates
#    its digests, its NEVRA is the expected one and its changelog records the
#    same full revision (the commit count alone does not identify a commit);
#    undamaged foreign-revision packages are left untouched and refuse the
#    build, debris is quarantined aside (never deleted) and replaced;
#  - success is declared only after the FINAL file itself passes validation —
#    a bare ln success is never enough.
set -euo pipefail

tarball=$(cd -- "$(dirname -- "$1")" && pwd -P)/$(basename -- "$1")
toolchain=$(cd -- "$2" && pwd -P)
outdir=${3:-}
here=$(cd -- "$(dirname -- "$0")" && pwd -P)
preview=$(dirname -- "$here")
[[ -n $outdir ]] || outdir="$preview/work/packages"
mkdir -p -- "$outdir/rpm"
# Absolute physical path: the bubblewrap bind of the scratch tree needs it.
outdir=$(cd -- "$outdir" && pwd -P)

base=$(basename -- "$tarball" .tar.xz)
# notepad-plus-plus-linux-x86_64-v8.9.9.1-137-g3799727f2
if [[ ! $base =~ ^notepad-plus-plus-linux-x86_64-v([0-9.]+)-([0-9]+)-g[0-9a-f]+$ ]]; then
    echo "tarball name does not carry a clean-revision describe: $base" >&2
    exit 1
fi
upstream=${BASH_REMATCH[1]}
count=${BASH_REMATCH[2]}
githash=${base##*-g}
revision="v$upstream-$count-g$githash"
rpmname="notepad-plus-plus-$upstream-alt1.$count.x86_64.rpm"
final="$outdir/rpm/$rpmname"

# --- stage the private copy first: the public path may be rewritten by a ---
# --- slow copy at any time; rpmbuild must read bytes that cannot change. ---
scratch=$(mktemp -d -- "$outdir/rpm/build.XXXXXX")
trap 'rm -rf -- "$scratch"' EXIT
mkdir -p -- "$scratch"/{SPECS,SOURCES,BUILD,RPMS,BUILDROOT,home}
cp -- "$tarball" "$scratch/SOURCES/"
copy="$scratch/SOURCES/$base.tar.xz"

# Verify exactly the bytes rpmbuild will read: the sidecar must name this
# tarball, its digest must match the private copy, and the copy must
# decompress to its end.
sidecar="$tarball.sha256"
if [[ ! -f $sidecar ]]; then
    echo "missing checksum sidecar next to the portable tarball: $sidecar" >&2
    echo "refusing to package unverified bytes" >&2
    exit 1
fi
expected=$(awk '{print $1}' < "$sidecar")
named=$(awk '{print $2}' < "$sidecar")
named=${named#\*}
if [[ ${#expected} -ne 64 || $named != "$(basename -- "$tarball")" ]]; then
    echo "checksum sidecar does not name this exact tarball or is malformed: $sidecar" >&2
    exit 1
fi
actual=$(sha256sum -- "$copy" | awk '{print $1}')
if [[ $actual != "$expected" ]]; then
    echo "checksum mismatch: sidecar $expected, staged bytes $actual" >&2
    echo "refusing to package inconsistent input" >&2
    exit 1
fi
if ! tar -tJf "$copy" > /dev/null 2>&1; then
    echo "staged portable tarball does not decompress to its end" >&2
    exit 1
fi
echo "input verified: $base sha256=$actual"

# validate_rpm <file>: rpm -K digests + expected NEVRA + same full revision.
validate_rpm() {
    local f=$1
    [[ -f $f ]] || return 1
    rpm -K -- "$f" > /dev/null 2>&1 || return 1
    local nevra
    nevra=$(rpm -qp --qf '%{NAME} %{VERSION} %{RELEASE} %{ARCH}' -- "$f" 2>/dev/null) || return 1
    [[ $nevra == "notepad-plus-plus $upstream alt1.$count x86_64" ]] || return 1
    rpm -qp --changelog -- "$f" 2>/dev/null | grep -qF -- "$revision" || return 1
    return 0
}

# is_rpm <file>: passes rpm -K but may belong to another revision.
is_rpm() {
    rpm -K -- "$1" > /dev/null 2>&1
}

# --- all decisions about the final artifact name under one lock, against ---
# --- one consistent state: reuse, refuse foreign, quarantine debris.      ---
exec 9> "$outdir/rpm/.publish.lock"
flock 9
if [[ -f $final ]]; then
    if validate_rpm "$final"; then
        echo "rpm $rpmname already published and validated; reusing it"
        echo "RPM: $final"
        exit 0
    fi
    if is_rpm "$final"; then
        echo "existing $rpmname is a valid RPM but fails identity or revision checks" >&2
        echo "NEVRA/revision embedded: $(rpm -qp --qf '%{NAME} %{VERSION} %{RELEASE} %{ARCH}' -- "$final" 2>/dev/null)" >&2
        echo "expected revision $revision — not confirming a foreign version; left untouched" >&2
        exit 1
    fi
    quarantine=$(mktemp -u -- "$outdir/rpm/.invalid.XXXXXX")
    mv -- "$final" "$quarantine"
    echo "quarantined undeployable file at the final name -> $(basename -- "$quarantine")"
fi
flock -u 9

sed -e "s|@UPSTREAM@|$upstream|g" -e "s|@COUNT@|$count|g" \
    -e "s|@REVISION@|$revision|g" \
    -e "s|@TARBALLNAME@|$base.tar.xz|g" \
    "$here/notepad-plus-plus.spec" > "$scratch/SPECS/notepad-plus-plus.spec"

echo "== rpmbuild $upstream-alt1.$count ($revision) inside the private toolchain namespace"
# The toolchain never installs on the host: its /usr/lib/rpm additions are merged
# into a private copy bound over the real one inside the namespace (overlay copy-up
# of host directories is impossible here — the host root filesystem itself belongs
# to an outer namespace — but a complete merged replacement needs no copy-up).
# ALT policy refuses builds as root, so the namespace keeps the real user id.
# The expensive build itself runs outside the lock; publication re-enters it.
rpmhome="$toolchain/rpmhome-merged"
if [[ ! -f $rpmhome/rpmbuildrc ]]; then
    mkdir -p -- "$rpmhome"
    cp -a /usr/lib/rpm/. "$rpmhome/"
    cp -a "$toolchain/root/usr/lib/rpm/." "$rpmhome/"
fi
bwrap --unshare-user --ro-bind / / --dev /dev --proc /proc \
    --ro-bind "$rpmhome" /usr/lib/rpm \
    --bind "$scratch" "$scratch" \
    /bin/sh -c '
        export PATH="'"$toolchain"'/root/usr/bin:/usr/bin:/bin"
        export LD_LIBRARY_PATH="'"$toolchain"'/root/usr/lib64"
        export HOME="'"$scratch"'/home" TMPDIR="'"$scratch"'"
        export MAGIC="'"$toolchain"'/root/usr/share/file4/magic.mgc"
        cd "'"$scratch"'"
        rpmbuild --define "_topdir '"$scratch"'" -bb SPECS/notepad-plus-plus.spec
    ' > "$scratch/rpmbuild.log" 2>&1 || { tail -30 "$scratch/rpmbuild.log" >&2; echo "rpmbuild failed, log tail above" >&2; exit 1; }

built=$(find "$scratch/RPMS" -name "*.rpm" | head -1)
[[ -f $built ]] || { echo "rpmbuild produced no rpm" >&2; exit 1; }
# Our own output is validated before it is ever linked into the final name.
if ! validate_rpm "$built"; then
    echo "freshly built rpm failed validation — internal inconsistency, not publishing" >&2
    exit 1
fi
# Publication re-enters the same lock: hard-link into the final name, no
# clobber; a concurrent same-revision builder reuses the first one — but the
# winner is validated, never confirmed blind.
flock 9
if [[ -f $final ]]; then
    echo "rpm $rpmname appeared while building; validating it"
elif ln -- "$built" "$final" 2>/dev/null; then
    echo "published $rpmname"
else
    echo "rpm $rpmname already published by a concurrent builder; validating it"
fi
flock -u 9
if ! validate_rpm "$final"; then
    echo "final $rpmname failed validation after publication" >&2
    exit 1
fi
echo "validated $rpmname"
echo "RPM: $final"
