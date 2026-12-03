#!/usr/bin/env python3
"""Targeted regression of the RPM publication integrity contract in
packaging/build-rpm.sh — the two holes found by independent acceptance:

  1. a tarball whose sha256 sidecar does not match its bytes must never
     produce a successful result or a new package;
  2. debris at the final RPM name must never be confirmed as "already
     published" — the script validates digests (rpm -K), the expected NEVRA
     and the embedded full revision before any reuse, quarantines debris
     aside (never deletes) and validates the final file again after linking.

Runs on tiny self-made portable-layout tarballs (a few KiB each), so no
editor build is needed; rpmbuild still runs for real through the private
toolchain (default /tmp/rpmbuild-toolchain, override with argv or
NPP_RPM_TOOLCHAIN). rc=0 only if every check passes.
"""
import hashlib
import io
import os
from pathlib import Path
import subprocess
import sys
import tarfile
import tempfile
import time

HERE = Path(__file__).resolve().parent
PREVIEW = HERE.parent
BUILDER = PREVIEW / 'packaging' / 'build-rpm.sh'
TOOLCHAIN = Path(sys.argv[1] if len(sys.argv) > 1
                 else os.environ.get('NPP_RPM_TOOLCHAIN', '/tmp/rpmbuild-toolchain'))

failures = []


def check(label, ok, detail=''):
    print(('PASS' if ok else 'FAIL'), label, detail, flush=True)
    if not ok:
        failures.append(label)


def make_portable(base_dir, describe):
    """Tiny tarball with the exact layout the spec repackages."""
    root = base_dir / describe
    payload = root / f'notepad-plus-plus-linux-x86_64-{describe}'
    lib = payload / 'lib' / 'notepad-plus-plus'
    lib.mkdir(parents=True)
    exe = lib / 'npp-linux-preview'
    exe.write_text('#!/bin/sh\necho tiny-preview\n')
    exe.chmod(0o755)
    for rel, content in {
        'share/applications/notepad-plus-plus.desktop': '[Desktop Entry]\nName=tiny\n',
        'share/icons/hicolor/256x256/apps/notepad-plus-plus.png': b'\x89PNG\r\n\x1a\n',
        'share/mime/packages/notepad-plus-plus.xml': '<mime-info/>\n',
        'share/doc/notepad-plus-plus/README': 'tiny\n',
    }.items():
        p = payload / rel
        p.parent.mkdir(parents=True, exist_ok=True)
        if isinstance(content, bytes):
            p.write_bytes(content)
        else:
            p.write_text(content)
    tarpath = root.parent / f'notepad-plus-plus-linux-x86_64-{describe}.tar.xz'
    with tarfile.open(tarpath, 'w:xz') as tar:
        tar.add(payload, arcname=payload.name)
    digest = hashlib.sha256(tarpath.read_bytes()).hexdigest()
    Path(str(tarpath) + '.sha256').write_text(f'{digest}  {tarpath.name}\n')
    return tarpath


def run_builder(tarball, dest):
    run = subprocess.run(
        [str(BUILDER), str(tarball), str(TOOLCHAIN), str(dest)],
        stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    return run.returncode, run.stdout


def rpmname_of(describe):
    ver, count = describe.lstrip('v').split('-')[:2]
    return f'notepad-plus-plus-{ver}-alt1.{count}.x86_64.rpm'


def rpm_ok(path):
    return subprocess.run(['rpm', '-K', str(path)],
                          stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode == 0


def main():
    if not (TOOLCHAIN / 'root/usr/bin/rpmbuild').exists():
        print(f'private rpmbuild toolchain missing at {TOOLCHAIN} — cannot run', file=sys.stderr)
        return 2
    tmp = Path(tempfile.mkdtemp(prefix='npp-rpm-integrity-', dir='/tmp'))
    print(f'scratch: {tmp}', flush=True)

    # Positive control payload, revision v9.9.9-1-gdeadbeef, and a foreign
    # same-count-different-commit revision v9.9.9-1-gcafebeef.
    work_a = tmp / 'a'
    work_a.mkdir()
    tar_a = make_portable(work_a, 'v9.9.9-1-gdeadbeef')
    name_a = rpmname_of('v9.9.9-1-gdeadbeef')

    # Case 1: zeroed sidecar — the exact independent-acceptance hole.
    side = Path(str(tar_a) + '.sha256')
    proper = side.read_text()
    side.write_text('0' * 64 + '  ' + tar_a.name + '\n')
    dest1 = tmp / 'out-zeroed'
    rc, out = run_builder(tar_a, dest1)
    check('zeroed input sha256 refused', rc != 0 and not (dest1 / 'rpm' / name_a).exists(),
          f'rc={rc}')

    # Case 2: sidecar missing entirely.
    side.unlink()
    dest2 = tmp / 'out-missing'
    rc, out = run_builder(tar_a, dest2)
    check('missing input sha256 refused', rc != 0 and not (dest2 / 'rpm' / name_a).exists(),
          f'rc={rc}')
    side.write_text(proper)

    # Case 3: 34 bytes of debris at the final name — the second hole.
    # Must heal: quarantine the debris, publish a valid rpm, rc=0.
    dest3 = tmp / 'out-debris'
    (dest3 / 'rpm').mkdir(parents=True)
    debris = dest3 / 'rpm' / name_a
    debris.write_bytes(b'interrupted native RPM publication')
    started = time.time()
    rc, out = run_builder(tar_a, dest3)
    check('debris at final name healed', rc == 0 and rpm_ok(debris),
          f'rc={rc} rpm-K={rpm_ok(debris)}')
    quarantined = list((dest3 / 'rpm').glob('.invalid.*'))
    check('debris quarantined aside, not deleted',
          len(quarantined) == 1 and quarantined[0].read_bytes() == b'interrupted native RPM publication',
          f'{len(quarantined)} quarantine entries')

    # Case 4: honest reuse — second run over the validated package is fast.
    started = time.time()
    rc, out = run_builder(tar_a, dest3)
    elapsed = time.time() - started
    check('validated existing package reused', rc == 0 and 'reusing' in out and elapsed < 20,
          f'rc={rc} {elapsed:.1f}s')

    # Case 5: foreign same-count revision — valid rpm, different commit hash.
    # Must refuse without touching the foreign package.
    work_b = tmp / 'b'
    work_b.mkdir()
    tar_b = make_portable(work_b, 'v9.9.9-1-gcafebeef')
    dest5 = tmp / 'out-foreign'
    (dest5 / 'rpm').mkdir(parents=True)
    foreign = dest5 / 'rpm' / name_a  # same count 1 -> same file name
    # Build the foreign rpm in its own outdir, then move it into place.
    rc, out = run_builder(tar_b, tmp / 'out-b')
    built_b = tmp / 'out-b' / 'rpm' / name_a
    if rc == 0 and built_b.exists():
        foreign.write_bytes(built_b.read_bytes())
    before = foreign.read_bytes()
    rc, out = run_builder(tar_a, dest5)
    check('foreign same-count revision refused', rc != 0 and foreign.read_bytes() == before,
          f'rc={rc} intact={foreign.read_bytes() == before}')

    # Case 6: correct input — positive control end to end.
    dest6 = tmp / 'out-clean'
    rc, out = run_builder(tar_a, dest6)
    final6 = dest6 / 'rpm' / name_a
    check('clean input builds validated rpm', rc == 0 and rpm_ok(final6), f'rc={rc}')
    if final6.exists():
        qf = subprocess.run(['rpm', '-qp', '--qf', '%{NAME} %{VERSION} %{RELEASE} %{ARCH}', str(final6)],
                            capture_output=True, text=True)
        check('expected NEVRA', qf.stdout.strip() == 'notepad-plus-plus 9.9.9 alt1.1 x86_64',
              qf.stdout.strip())
        clog = subprocess.run(['rpm', '-qp', '--changelog', str(final6)], capture_output=True, text=True)
        check('revision embedded in changelog', 'v9.9.9-1-gdeadbeef' in clog.stdout)

    # Case 7: two concurrent builders over pre-placed debris — decisions under
    # one lock: exactly one quarantine entry, both succeed, final validates.
    dest7 = tmp / 'out-concurrent'
    (dest7 / 'rpm').mkdir(parents=True)
    (dest7 / 'rpm' / name_a).write_bytes(b'interrupted native RPM publication')
    proc1 = subprocess.Popen([str(BUILDER), str(tar_a), str(TOOLCHAIN), str(dest7)],
                             stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    proc2 = subprocess.Popen([str(BUILDER), str(tar_a), str(TOOLCHAIN), str(dest7)],
                             stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    out1, _ = proc1.communicate()
    out2, _ = proc2.communicate()
    final7 = dest7 / 'rpm' / name_a
    quar7 = list((dest7 / 'rpm').glob('.invalid.*'))
    check('concurrent builders over debris both succeed',
          proc1.returncode == 0 and proc2.returncode == 0 and rpm_ok(final7),
          f'rc={proc1.returncode}/{proc2.returncode}')
    check('exactly one quarantine entry under the lock', len(quar7) == 1,
          f'{len(quar7)} entries')

    print()
    if failures:
        print(f'FAIL rpm-integrity: {len(failures)} checks failed: {failures}')
        return 1
    print('PASS rpm-integrity: input verification, debris quarantine, validated reuse, foreign refusal')
    return 0


if __name__ == '__main__':
    sys.exit(main())
