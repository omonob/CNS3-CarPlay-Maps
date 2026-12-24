#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Windows integration tests for the checker. Never execute a binary from a supplied ZIP."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import zipfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from build_packages import (PREFIX, VERSIONS, UI, SUMS, approved_files, edition, expect,
                            safe, sums)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--driver", type=Path, default=ROOT / "build/ui/tests/CheckTests.exe")
    ap.add_argument("--packages", type=Path, default=ROOT / "build/dist/R76")
    ap.add_argument("--inputs", type=Path, help="optional local version to manifest/root pairs")
    cfg = ap.parse_args()
    driver = cfg.driver.resolve(strict=True)
    inputs = json.loads(cfg.inputs.read_text(encoding="utf-8-sig")) if cfg.inputs else {}
    if cfg.inputs:
        expect(set(inputs)==set(VERSIONS), "expected one pair per version")
    (ROOT / "build").mkdir(exist_ok=True)
    work = Path(tempfile.mkdtemp(prefix="checker-", dir=str(ROOT / "build"))).resolve()
    source = approved_files()
    counter = 0

    def check(directory, expected, mnf="-", component_root="-"):
        nonlocal counter
        p = subprocess.run([str(driver), str(directory), str(mnf), str(component_root)],
                           cwd=str(ROOT), check=False, capture_output=True, timeout=30)
        expect(p.returncode==0, "checker driver failed with status " + str(p.returncode))
        row = p.stdout.decode("ascii").strip().split()
        expect(row==expected.split(), "unexpected check: " + str(row) + " / " + expected)
        counter += 1

    expected_outer = (cfg.packages / SUMS).read_text(encoding="ascii").splitlines()
    expect(len(expected_outer)==4, "expected four archive hashes")
    for line in expected_outer:
        checksum, name = line.split("  ",1)
        expect(safe(name).name==name and name.startswith(PREFIX) and name.endswith(".zip"),
               "invalid package name")
        expect(hashlib.sha256((cfg.packages/name).read_bytes()).hexdigest()==checksum,
               "outer archive digest mismatch")
    for v, mu in VERSIONS.items():
        stem = PREFIX + v + (("-MU"+mu) if mu!=v else "") + "-320-aarch64"
        root = work / v
        originals = edition(source, v)
        originals[UI] = (ROOT / "preflight" / UI).read_bytes()
        originals[SUMS] = sums(originals)
        with zipfile.ZipFile(cfg.packages / (stem+".zip")) as zip_in:
            expect(zip_in.testzip() is None and not zip_in.comment, "ZIP error")
            expect(sorted(zip_in.namelist())==sorted(stem+"/"+k for k in originals), "unexpected files")
            for name, content in originals.items():
                path = root / safe(name)
                expect(work in path.resolve().parents, "invalid extraction target")
                info = zip_in.getinfo(stem+"/"+name)
                expect(info.file_size==len(content) and not info.comment and not info.extra
                       and zip_in.read(info)==content, "ZIP contents differ from approved build")
                path.parent.mkdir(parents=True, exist_ok=True)
                with path.open("xb") as f:
                    f.write(content)
        ok = v+" Good Skip Skip 0 14 0"
        check(root, ok)
        check(root, v+" Good Bad Bad 0 14 0", work/"not-present.mnf", work/"no-files")
        if inputs:
            current = inputs[v]
            check(root, v+" Good Good Good 9 14 1", current["manifest"], current["root"])
            check(root, v+" Good Good Skip 0 14 0", current["manifest"])
            check(root, v+" Good Skip Good 9 14 0", "-", current["root"])
            for other in VERSIONS:
                if other == v:
                    continue
                check(root, v+" Good Bad Good 9 14 0", inputs[other]["manifest"], current["root"])
                hits = 6 if "0436" not in (v,other) else 0
                check(root, v+" Good Good Bad "+str(hits)+" 14 0", current["manifest"], inputs[other]["root"])
        # Mutations affect only this test's new copies.
        for key in ("lib/libcns3-maps-"+v+".so", "profile/identity.json",
                    "profile/"+v+".sha256", "include/cns3_maps.h", UI):
            bad = originals[key]+b"!"
            (root / key).write_bytes(bad)
            check(root, v+" Bad Skip Skip 0 0 0")
            if key != UI:
                altered = dict(originals)
                altered.pop(SUMS)
                altered[key] = bad
                (root / SUMS).write_bytes(sums(altered))
                check(root, "unknown Bad Skip Skip 0 0 0")
                (root / SUMS).write_bytes(originals[SUMS])
            (root / key).write_bytes(originals[key])
        lines = originals[SUMS].splitlines(keepends=True)
        altered = [b"".join(lines[:-1]), b"".join(lines[:-1]+[lines[-2]]),
                   originals[SUMS].replace(b"  README.md",b"  ../README.md"),
                   originals[SUMS].replace(b"  README.md",b"  /README.md"),
                   originals[SUMS].replace(b"\n",b"\r\n"), b"a"*17000, b""]
        for payload in altered:
            (root / SUMS).write_bytes(payload)
            check(root, "unknown Bad Skip Skip 0 0 0")
        (root / SUMS).write_bytes(originals[SUMS])
        check(root, ok)
    print("PASS: %d preflight cases across %d archives; optional component matrix: %s"
          % (counter, len(VERSIONS), "checked" if inputs else "not supplied"))


if __name__ == "__main__":
    main()
