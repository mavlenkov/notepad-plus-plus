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
set -euo pipefail

tarball=$(cd -- "$(dirname -- "$1")" && pwd -P)/$(basename -- "$1")
toolchain=$(cd -- "$2" && pwd -P)
outdir=${3:-}
here=$(cd -- "$(dirname -- "$0")" && pwd -P)
preview=$(dirname -- "$here")
[[ -n $outdir ]] || outdir="$preview/work/packages"
mkdir -p -- "$outdir/rpm"

base=$(basename -- "$tarball" .tar.xz)
# notepad-plus-plus-linux-x86_64-v8.9.9.1-137-g3799727f2
if [[ ! $base =~ ^notepad-plus-plus-linux-x86_64-v([0-9.]+)-([0-9]+)-g[0-9a-f]+$ ]]; then
    echo "tarball name does not carry a clean-revision describe: $base" >&2
    exit 1
fi
upstream=${BASH_REMATCH[1]}
count=${BASH_REMATCH[2]}
rpmname="notepad-plus-plus-$upstream-alt1.$count.x86_64.rpm"
final="$outdir/rpm/$rpmname"

# Published already? The artifact is content-fixed per revision — never rebuild
# over it, never overwrite (same discipline as the portable pair).
if [[ -f $final ]]; then
    echo "rpm $rpmname already published; reusing it"
    echo "RPM: $final"
    exit 0
fi

scratch=$(mktemp -d -- "$outdir/rpm/build.XXXXXX")
trap 'rm -rf -- "$scratch"' EXIT
mkdir -p -- "$scratch"/{SPECS,SOURCES,BUILD,RPMS,BUILDROOT,home}
cp -- "$tarball" "$scratch/SOURCES/"

sed -e "s|@UPSTREAM@|$upstream|g" -e "s|@COUNT@|$count|g" \
    -e "s|@TARBALLNAME@|$base.tar.xz|g" \
    "$here/notepad-plus-plus.spec" > "$scratch/SPECS/notepad-plus-plus.spec"

echo "== rpmbuild $upstream-alt1.$count inside the private toolchain namespace"
# The toolchain never installs on the host: its /usr/lib/rpm additions are merged
# into a private copy bound over the real one inside the namespace (overlay copy-up
# of host directories is impossible here — the host root filesystem itself belongs
# to an outer namespace — but a complete merged replacement needs no copy-up).
# ALT policy refuses builds as root, so the namespace keeps the real user id.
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
# Same publication discipline as the portable pair: hard-link into the final
# name, no clobber; a concurrent same-revision builder reuses the first one.
if ln -- "$built" "$final" 2>/dev/null; then
    echo "published $rpmname"
else
    echo "rpm $rpmname already published by a concurrent builder; reusing it"
fi
echo "RPM: $final"
