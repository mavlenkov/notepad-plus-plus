"""Regression for the package publication protocol (packaging/publish-package.sh)
on tiny synthetic tarballs — no editor build. Covers the two holes that the
interrupted-writer analysis exposed:

  1. a complete archive left WITHOUT its checksum (new-protocol builder killed
     between the two links) must be adopted and healed, never overwritten;
  2. partial bytes left straight in the final name (legacy writer killed
     mid-stream) must never receive a checksum: the debris is quarantined and
     the builder's own completed stage published instead;

plus the stability promises around them: a valid existing pair is never
clobbered, an orphan checksum is debris, a contradicting checksum stops the
publication loudly, and concurrent publishers serialize into exactly one
consistent pair.
"""

import hashlib
import io
import lzma
from pathlib import Path
import subprocess
import sys
import tarfile
import tempfile

sys.dont_write_bytecode = True
from sessions import preview

PUBLISH = preview / "packaging/publish-package.sh"
NAME = "notepad-plus-plus-linux-x86_64-v0.0.0-0-gtest"


def tiny_tarball(payload: bytes) -> bytes:
    buffer = io.BytesIO()
    with tarfile.open(fileobj=buffer, mode="w") as archive:
        info = tarfile.TarInfo(NAME + "/payload.bin")
        info.size = len(payload)
        archive.addfile(info, io.BytesIO(payload))
    return lzma.compress(buffer.getvalue(), preset=1)


def make_stage(directory: Path, payload: bytes) -> Path:
    stage = directory / "stage.tar.xz"
    stage.write_bytes(tiny_tarball(payload))
    return stage


def publish(stage: Path, out: Path):
    return subprocess.run([str(PUBLISH), str(stage), str(out), NAME],
                          capture_output=True, text=True)


def pair_state(out: Path):
    final = out / f"{NAME}.tar.xz"
    checksum = Path(str(final) + ".sha256")
    result = {"archive": final.read_bytes() if final.exists() else None,
              "checksum": checksum.read_text().strip() if checksum.exists() else None}
    return result


def sha_line(data: bytes) -> str:
    return f"{hashlib.sha256(data).hexdigest()}  {NAME}.tar.xz"


def valid_xz(data: bytes) -> bool:
    try:
        lzma.decompress(data)
        return True
    except lzma.LZMAError:
        return False


def main():
    failures = []

    def check(label, condition, detail=""):
        print(f"{'PASS' if condition else 'FAIL'} {label}", flush=True)
        if not condition:
            failures.append(f"{label}: {detail}")

    with tempfile.TemporaryDirectory(prefix="publish-regression-") as temp:
        base = Path(temp)

        # 1. Legacy partial debris in the final name: xz magic, truncated junk.
        out = base / "legacy" / "packages"
        out.mkdir(parents=True)
        final = out / f"{NAME}.tar.xz"
        debris = b"\xfd7zXZ\x00interrupted previous package"
        final.write_bytes(debris)
        own = make_stage(base, b"own complete build")
        result = publish(own, out)
        state = pair_state(out)
        check("legacy-partial: publisher succeeds", result.returncode == 0, result.stderr[-200:])
        check("legacy-partial: final is the own complete archive",
              state["archive"] == own.read_bytes() and valid_xz(state["archive"] or b""))
        check("legacy-partial: checksum matches the published archive",
              state["checksum"] == sha_line(state["archive"] or b""))
        check("legacy-partial: debris quarantined, not destroyed",
              any(p.name.startswith(".invalid") and p.read_bytes() == debris for p in out.iterdir()))
        check("legacy-partial: debris never checksummed",
              state["checksum"] != sha_line(debris))

        # 2. Complete archive without checksum: adopted and healed, not overwritten.
        out = base / "interrupted" / "packages"
        out.mkdir(parents=True)
        final = out / f"{NAME}.tar.xz"
        existing = tiny_tarball(b"first complete build")
        final.write_bytes(existing)
        own = make_stage(base, b"second complete build, different bytes")
        result = publish(own, out)
        state = pair_state(out)
        check("interrupted: publisher succeeds", result.returncode == 0, result.stderr[-200:])
        check("interrupted: existing complete archive adopted, not overwritten",
              state["archive"] == existing)
        check("interrupted: checksum healed from the validated bytes",
              state["checksum"] == sha_line(existing))

        # 3. Valid pair pre-exists: never clobbered.
        out = base / "stable" / "packages"
        out.mkdir(parents=True)
        final = out / f"{NAME}.tar.xz"
        final.write_bytes(existing)
        Path(str(final) + ".sha256").write_text(sha_line(existing) + "\n")
        result = publish(own, out)
        state = pair_state(out)
        check("stable-pair: publisher succeeds", result.returncode == 0, result.stderr[-200:])
        check("stable-pair: pair untouched", state["archive"] == existing)

        # 4. Orphan checksum without archive: quarantined as debris.
        out = base / "orphan" / "packages"
        out.mkdir(parents=True)
        final = out / f"{NAME}.tar.xz"
        orphan = sha_line(existing) + "\n"
        Path(str(final) + ".sha256").write_text(orphan)
        result = publish(own, out)
        state = pair_state(out)
        check("orphan-sum: own archive published", state["archive"] == own.read_bytes())
        check("orphan-sum: orphan quarantined",
              any(p.name.startswith(".invalid") and p.read_text() == orphan for p in out.iterdir()))

        # 5. Contradicting checksum for a valid archive: loud refusal, nothing overwritten.
        out = base / "contradict" / "packages"
        out.mkdir(parents=True)
        final = out / f"{NAME}.tar.xz"
        final.write_bytes(existing)
        wrong = sha_line(b"some other bytes") + "\n"
        Path(str(final) + ".sha256").write_text(wrong)
        result = publish(own, out)
        state = pair_state(out)
        check("contradiction: publisher refuses", result.returncode != 0)
        check("contradiction: archive untouched, checksum untouched",
              state["archive"] == existing and state["checksum"] == wrong.strip())

        # 6. Concurrent publishers serialize into exactly one consistent pair.
        out = base / "concurrent" / "packages"
        out.mkdir(parents=True)
        (base / "a").mkdir()
        (base / "b").mkdir()
        stage_a = make_stage(base / "a", b"builder A")
        stage_b = make_stage(base / "b", b"builder B")
        procs = [subprocess.Popen([str(PUBLISH), str(s), str(out), NAME],
                                  stdout=subprocess.PIPE, stderr=subprocess.PIPE)
                 for s in (stage_a, stage_b)]
        rcs = [p.wait() for p in procs]
        state = pair_state(out)
        final = out / f"{NAME}.tar.xz"
        check("concurrent: both publishers exit cleanly", all(rc == 0 for rc in rcs))
        check("concurrent: exactly one winner content, pair consistent",
              state["archive"] in (stage_a.read_bytes(), stage_b.read_bytes())
              and state["checksum"] == sha_line(state["archive"] or b""))
        check("concurrent: published archive is valid xz", valid_xz(state["archive"] or b""))

    if failures:
        print("FAIL package-publish regression:", *failures, sep="\n  ", flush=True)
        return 1
    print("PASS package-publish: adoption, healing, quarantine, stability and concurrency "
          "on the real publication protocol", flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
