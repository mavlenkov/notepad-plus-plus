#!/usr/bin/env bash
# Fetch the ALT p11 rpm-build toolchain into a private directory without installing
# anything on the host. Every .rpm is verified against the configured ALT repository
# metadata exactly the way apt would consume it: the URI list comes from
# `apt-get --print-uris`, the byte size from `apt-cache show`, and the BLAKE2b digest
# from the signed binary pkglist record (the 128-hex blob after the MD5 field).
# A mirror may be substituted (mirror.yandex.ru/altlinux/p11 serves the same branch)
# — the verification metadata is identical because it is the branch content itself.
#
# Usage: fetch-rpmbuild.sh <target-dir>
set -euo pipefail

target=$(cd -- "$(dirname -- "$1")" 2>/dev/null && pwd -P)/$(basename -- "$1") 2>/dev/null || target=$1
mkdir -p -- "$target/cache/partial" "$target/rpms" "$target/root"

echo "== resolving the rpm-build closure through the configured ALT metadata"
mapfile -t uris < <(apt-get -o Dir::Cache::Archives="$target/cache" --print-uris -y install rpm-build 2>/dev/null \
    | grep "^'" | awk -F"'" '{print $2}')
[[ ${#uris[@]} -gt 0 ]] || { echo "no URIs resolved — check the ALT repository configuration" >&2; exit 1; }
echo "${#uris[@]} packages in the closure"

python3 - "$target" "${uris[@]}" <<'PYEOF'
import hashlib
import re
import subprocess
import sys
import urllib.request
from pathlib import Path

target = Path(sys.argv[1])
uris = sys.argv[2:]

# BLAKE2b digests live in the binary pkglist: after the .rpm filename record come
# the MD5 hex string and the 128-character BLAKE2b hex string.
def blake2b_of(filename):
    for lst in Path("/var/lib/apt/lists").glob("*pkglist.classic*"):
        data = lst.read_bytes()
        needle = filename.encode() + b"\x00"
        i = data.find(needle)
        while i != -1:
            window = data[i + len(needle):i + len(needle) + 400]
            md5 = re.search(rb"([0-9a-f]{32})\x00([0-9a-f]{128})\x00", window)
            if md5:
                return md5.group(2).decode()
            i = data.find(needle, i + 1)
    return None

def size_of(package, filename):
    out = subprocess.run(["apt-cache", "show", package], capture_output=True, text=True).stdout
    for record in out.split("\n\n"):
        if f"Filename: {filename}" in record:
            m = re.search(r"^Size: (\d+)$", record, re.M)
            if m:
                return int(m.group(1))
    return None

failures = []
for uri in uris:
    filename = uri.rsplit("/", 1)[-1]
    package = re.split(r"-[0-9]", filename)[0]
    dest = target / "rpms" / filename
    expected_size = size_of(package, filename)
    expected_hash = blake2b_of(filename)
    if expected_size is None or expected_hash is None:
        failures.append(f"{filename}: not found in the repository metadata")
        continue
    if not dest.exists() or dest.stat().st_size != expected_size:
        # The branch content is identical across mirrors and the verification
        # metadata does not change; fall back when the primary mirror is down.
        mirror = re.sub(r"^http://ftp\.altlinux\.org/pub/distributions/ALTLinux/",
                        "https://mirror.yandex.ru/altlinux/", uri)
        # Probe the primary mirror once per run: when it is unreachable every
        # file goes to the fallback directly instead of paying a timeout each.
        global primary_down
        if "primary_down" not in globals():
            try:
                probe = urllib.request.urlopen(urllib.request.Request(uri, method="HEAD"), timeout=15)
                probe.close()
                primary_down = False
            except Exception:
                primary_down = True
                print("primary mirror unreachable; using mirror.yandex.ru for this run", flush=True)
        candidates = [mirror, uri] if primary_down else [uri, mirror]
        last_error = None
        for candidate in dict.fromkeys(candidates):
            try:
                print(f"fetch {filename} from {candidate.split('/')[2]}", flush=True)
                with urllib.request.urlopen(candidate, timeout=120) as response, open(dest, "wb") as out:
                    while True:
                        chunk = response.read(1 << 20)
                        if not chunk:
                            break
                        out.write(chunk)
                last_error = None
                break
            except Exception as error:  # try the mirror before giving up
                last_error = error
                dest.unlink(missing_ok=True)
        if last_error is not None:
            failures.append(f"{filename}: download failed: {last_error}")
            continue
    actual_size = dest.stat().st_size
    actual_hash = hashlib.blake2b(dest.read_bytes()).hexdigest()
    if actual_size != expected_size:
        failures.append(f"{filename}: size {actual_size} != metadata {expected_size}")
    elif actual_hash != expected_hash:
        failures.append(f"{filename}: BLAKE2b mismatch with the signed metadata")
    else:
        print(f"verified {filename}: size {actual_size}, BLAKE2b ok", flush=True)

if failures:
    print("metadata verification FAILED:", *failures, sep="\n  ", file=sys.stderr)
    sys.exit(1)
print(f"all {len(uris)} packages verified against the ALT metadata", flush=True)
PYEOF

echo "== extracting into $target/root (host untouched)"
for rpm in "$target/rpms"/*.rpm; do
    (cd "$target/root" && rpm2cpio "$rpm" | cpio -idm --quiet)
done
echo "toolchain ready: $target/root"
