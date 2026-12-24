# SPDX-License-Identifier: MIT
"""Read-only identity check over an *extracted* app subset. Does not run firmware."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import sys

BASE = Path(__file__).resolve().parent
PROFILES = BASE / "profiles"
VERSIONS = ("0436", "0916", "0919")
FILES = ("usr/bin/tsd.sal.app", "usr/bin/tsd.system.displaymanager.mib3",
         "usr/lib/libtsd.system.displaymanager.so") + tuple(
    "usr/lib/libext.apple.carplay." + name + ".so"
    for name in ("airplay", "coreutils", "support", "screenstream",
                 "audiostream", "audioconverter"))


def require(ok, message):
    if not ok:
        raise ValueError(message)


def digest(path):
    with path.open("rb") as fp:
        h = hashlib.sha256()
        for chunk in iter(lambda: fp.read(1024 * 1024), b""):
            h.update(chunk)
    return h.hexdigest()


def normalize(label):
    if label == "0463":
        return "0436"
    require(label in VERSIONS, "unsupported external version")
    return label


def unique(pairs):
    d = dict(pairs)
    require(len(d) == len(pairs), "duplicate JSON field")
    return d


def read_json(path):
    return json.loads(path.read_text(encoding="utf-8-sig"), object_pairs_hook=unique)


def load():
    index = read_json(PROFILES / "index.json")
    targets = index.pop("targets")
    require(index == dict(schema=1, cluster="320", panel=[1024, 384],
                          navigation=[1010, 376], stream_type=111, fps_limit=30,
                          ts_per_group=6), "unknown geometry or transport")
    require(set(targets) == set(VERSIONS), "incomplete targets")
    seen = set()
    for label in VERSIONS:
        entry = targets[label]
        mu = "0463" if label == "0436" else label
        require(entry["mu"] == mu and
                entry["release"] == "CNS3_CN_VWMQB_P" + mu[1:] + "0J" and
                re.fullmatch(mu[1:] + r"\.0\.[0-9]+", entry["package"]),
                label + ": inconsistent train or version")
        table = PROFILES / (label + ".sha256")
        require(re.fullmatch("[a-f0-9]{64}", entry["main_mnf_sha256"]) and
                entry["components_sha256"] == digest(table), label + ": bad manifest checksum")
        rows = table.read_text(encoding="ascii").splitlines()
        require(len(rows) == len(FILES), label + ": incomplete component list")
        for row, name in zip(rows, FILES):
            require(re.fullmatch("[0-9a-f]{64}  " + re.escape(name), row),
                    label + ": wrong path/order/format: " + name)
        entry["hashes"] = [row[:64] for row in rows]
        require(entry["components_sha256"] not in seen, "duplicate fingerprint")
        seen.add(entry["components_sha256"])
    return targets


def identify(label, manifest, root):
    label = normalize(label)
    entries = load()
    row = entries[label]
    main = read_json(manifest)
    require((main.get("MuVersion"), main.get("Release"), main.get("PackageVersion")) ==
            (row["mu"], row["release"], row["package"]), "firmware version mismatch")
    require(digest(manifest) == row["main_mnf_sha256"], "unexpected original main.mnf bytes")
    base = root.resolve(strict=True)
    measured = []
    for name in FILES:
        path = (base / name).resolve(strict=True)
        require(base in path.parents and path.is_file(), "not an extracted file: " + name)
        measured.append(digest(path))
    matches = {v: sum(a == b for a, b in zip(measured, target["hashes"]))
               for v, target in entries.items()}
    for name, actual, expected in zip(FILES, measured, row["hashes"]):
        require(actual == expected, "MISMATCH " + name)
    measured_table = "".join(h + "  " + f + "\n" for h, f in zip(measured, FILES))
    stamp = hashlib.sha256(measured_table.encode("ascii")).hexdigest()
    require(stamp == row["components_sha256"], "unexpected normalized component list")
    return dict(external=label, mu=row["mu"], release=row["release"], package=row["package"],
                components_sha256=stamp, component_matches=matches, main_mnf_match=True)


def check_matrix(local):
    require(set(local) == set(VERSIONS), "supply all three input pairs")
    results = {}
    for v in VERSIONS:
        spec = local[v]
        mnf, root = Path(spec["manifest"]), Path(spec["root"])
        results[v] = identify(v, mnf, root)
        require([k for k, n in results[v]["component_matches"].items() if n == 9] == [v],
                "unexpected full match")
        for other in VERSIONS:
            if other != v:
                for wrong_mnf, wrong_root, expected in (
                    (Path(local[other]["manifest"]), root, "firmware version mismatch"),
                    (mnf, Path(local[other]["root"]), "MISMATCH ")
                ):
                    try:
                        identify(v, wrong_mnf, wrong_root)
                    except ValueError as err:
                        require(str(err).startswith(expected), str(err))
                    else:
                        raise ValueError("accepted cross-version files")
    return {"matched": results, "rejected_other_manifests": 6, "rejected_other_roots": 6}


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("version", choices=VERSIONS + ("0463",))
    cli.add_argument("manifest", type=Path, help="original Meta/main.mnf")
    cli.add_argument("root", type=Path, help="extracted files, with usr/ below")
    args = cli.parse_args()
    try:
        print(json.dumps(identify(args.version, args.manifest, args.root), indent=2))
    except (OSError, ValueError, KeyError, TypeError) as exc:
        print("REFUSED:", exc, file=sys.stderr)
        sys.exit(3)
