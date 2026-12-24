#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Check the R76 release using the Python standard library. No binary is loaded."""
import json
from pathlib import Path
import re
from profiles import VERSIONS, digest, load, read_json, require

ROOT = Path(__file__).resolve().parents[1]
RELEASE = ROOT / "maps/release"


def check():
    profiles = load()
    report = read_json(RELEASE / "validation.json")
    require(report["status"]=="PASS" and report["aarch64_objects_emulated"] and
            report["aarch64_linux_so_emulated"] and report["qemu"].startswith("qemu-aarch64") and
            not any(report[key] for key in ("head_unit_connected","phone_negotiation",
                "installed","visible_cluster_validated","target_linux_so_loaded",
                "stock_files_executed")), "unexpected release scope")
    require(set(report["targets"])==set(VERSIONS), "wrong version set")
    require(report["sanitized_regression_cases"]==dict(coordinator=41,queue=25,video=27),
            "regression report incomplete")
    stock = report["stock_identities"]
    require(stock["rejected_other_manifests"]==6 and stock["rejected_other_roots"]==6,
            "cross-version controls missing")
    paths = {"maps/release/validation.json", "maps/check_release.py", "maps/README.md"}
    for name, expected in report["source_sha256"].items():
        require(re.fullmatch(r"(maps/(include/|profiles/|src/|tests/)?[a-zA-Z0-9_.-]+|"
                             r"source/altscreen_frame_protocol\.h|tests/fixture\.h264)", name)
                and (ROOT / name).is_file() and digest(ROOT / name)==expected,
                "source changed since test: "+name)
        paths.add(name)
    require({"maps/src/maps.c","maps/src/mux.c","maps/src/video.c","maps/src/cns3_avb_queue.c",
             "maps/src/cns3_output_session.c","maps/profiles/index.json",
             "maps/run.py","tests/fixture.h264"} <= paths, "incomplete source hashes")
    results = []
    for v, spec in profiles.items():
        row = report["targets"][v]
        require(row["sanitizer_matches_host"] and
                set(row["rejected_profiles"])==set(VERSIONS)-{v}, v+": profile rejection")
        verified = stock["matched"][v]
        matrix = {other:sum(a==b for a,b in zip(spec["hashes"],cols["hashes"]))
                  for other,cols in profiles.items()}
        require(verified["main_mnf_match"] and verified["components_sha256"] ==
                spec["components_sha256"] and verified["component_matches"]==matrix and
                (verified["external"],verified["mu"],verified["release"],verified["package"]) ==
                (v,spec["mu"],spec["release"],spec["package"]), v+": identity mismatch")
        name = "libcns3-maps-"+v+".so"
        lib = RELEASE/v/name
        paths.add(lib.relative_to(ROOT).as_posix())
        payload = lib.read_bytes()
        arm = row["aarch64"]
        require(not re.search(rb"/mnt/[a-z]/|/home/|[A-Za-z]:[\\/]Users[\\/]",payload),
                v+": host path in binary")
        require(arm["soname"]==name and len(payload)==arm["size"] and
                digest(lib)==arm["sha256"] and payload[:6]==b"\x7fELF\x02\x01" and
                payload[16:20]==b"\x03\x00\xb7\x00", v+": ELF or hash mismatch")
        for field in (name,"CNS3_MAPS_R76",spec["components_sha256"],spec["release"],spec["package"]):
            require(field.encode("ascii")+b"\0" in payload, v+": missing build identity")
        qemu = row["qemu_linux"]
        require(qemu["so_sha256"]==arm["sha256"] and qemu["loader_selection_checked"] and
                qemu["host_statistics_match"] and qemu["rejected_profiles"]==row["rejected_profiles"] and
                qemu["ts_sha256"]==row["aarch64_objects_ts_sha256"], v+": ARM Linux replay mismatch")
        scenarios = {"numbered":90,"fixture":60,"recovery":73,"timed_recovery":73}
        require(set(row["replay"])==set(scenarios)==set(qemu["ts_sha256"]), v+": missing scenario")
        for scenario,n in scenarios.items():
            case = row["replay"][scenario]
            ts = case["transport"]
            timed = scenario=="timed_recovery"
            gap = timed or scenario=="recovery"
            require(case["version"]==v and case["cases"]>=44 and
                    case["frames"]==case["identical_decoded_frames"]==n
                    and case["stream_on"]==case["stream_off"]==case["mock_restores"]==1
                    and case["queued"]==case["returned"]>0 and ts["bytes"]==1128*case["queued"]
                    and ts["pts"]==n and ts["pts_step"]==3000 and ts["group_bytes"]==1128
                    and ts["psi_crc"]==2*ts["pcr"]>0
                    and ts["sha256"]==row["aarch64_objects_ts_sha256"][scenario]
                    and re.fullmatch(r"[a-f0-9]{64}",case["decoded_pixel_sequence_sha256"])
                    and case["source_gap"]==case["idr_requests"]==int(gap)
                    and case["polls"]==(89 if timed else 0) and case["map_present"]==int(not timed)
                    and ts["resume_pts"]==(144019 if timed else 93000 if gap else None)
                    and case["skipped"]==(16 if gap else 0)
                    and ts["discontinuities"]==([14] if gap else []), v+": "+scenario)
        batch, live = row["replay"]["recovery"], row["replay"]["timed_recovery"]
        require(batch["decoded_pixel_sequence_sha256"]==live["decoded_pixel_sequence_sha256"]
                and batch["transport"]["sha256"]!=live["transport"]["sha256"],
                v+": heartbeat must change transport timing, not pixels")
        results.append((v,arm["sha256"]))
    expected_lines = [digest(ROOT / path)+"  "+path for path in sorted(paths)]
    lines = (RELEASE/"SHA256SUMS").read_text(encoding="ascii").splitlines()
    require(lines==expected_lines, "manifest mismatch")
    print(json.dumps(dict(status="PASS",files=len(paths),aarch64=dict(results),
                          scope="local release bytes and recorded results only"), indent=2))


if __name__=="__main__":
    check()
