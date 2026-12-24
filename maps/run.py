#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Build the R76 application-only patch and run synthetic replay; never runs firmware."""
import argparse
from hashlib import sha256
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

from profiles import VERSIONS, check_matrix, digest, load, read_json, require

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "maps/tests"))
import media

def sources():
    inputs = [Path("source/altscreen_frame_protocol.h"), Path("tests/fixture.h264")]
    for sub in ("maps/include", "maps/src", "maps/tests", "maps/profiles"):
        inputs.extend(p for p in Path(sub).iterdir() if p.is_file() and
                      p.suffix in (".py", ".c", ".h", ".ld", ".map", ".sha256", ".json"))
    inputs.extend((Path("maps/run.py"), Path("maps/profiles.py")))
    return {str(p): digest(p) for p in sorted(inputs)}


CFLAGS = ["-std=c11", "-D_POSIX_C_SOURCE=200809L", "-Wall", "-Wextra", "-Werror",
          "-O2", "-Imaps/include", "-Imaps/src", "-Isource"]
ASAN = ["-O1", "-fsanitize=address,undefined", "-fno-omit-frame-pointer"]
SRC = ["maps/src/" + s + ".c" for s in
       ("maps", "mux", "video", "cns3_avb_queue", "cns3_output_session")]
EXPORTS = {"maps_build_identity", "maps_display_request", "maps_create", "maps_arm",
           "maps_check_config", "maps_push", "maps_poll",
           "maps_teardown", "maps_recover", "maps_read_status", "maps_destroy"}


def run(cmd, env=None):
    p = subprocess.run(list(map(str, cmd)), env=env, capture_output=True, timeout=120)
    if p.returncode:
        raise RuntimeError(" ".join(map(str,cmd)) + f" -> {p.returncode}\n" +
                           (p.stdout + p.stderr).decode(errors="replace")[-3500:])
    return p.stdout.decode()


def dump(path, obj):
    path.write_text(json.dumps(obj, indent=2, sort_keys=True) + "\n", encoding="utf-8")


def toolchain(toolroot):
    env = dict(os.environ)
    if toolroot:
        root = toolroot.resolve(strict=True)
        env["PATH"] = str(root/"usr/bin") + ":/usr/bin:/bin"
        env["LD_LIBRARY_PATH"] = str(root/"usr/lib/x86_64-linux-gnu")
        cc = [root/"usr/bin/aarch64-linux-gnu-gcc-9", "--sysroot=" + str(root)]
    else:
        cc = [os.environ.get("AARCH64_CC", "aarch64-linux-gnu-gcc")]
    require("aarch64" in run(cc + ["-dumpmachine"], env), "not AArch64 GCC")
    return cc, env


def identity(v, spec):
    return [v, spec["mu"], spec["release"], spec["package"], spec["components_sha256"]]


def inspect(lib, arm):
    text = run(["readelf", "-h", "-d", "-V", "--wide", lib])
    require(("AArch64" in text) == arm and "DYN " in text, "ELF class/machine")
    require(f"Library soname: [{lib.name}]" in text, "soname mismatch")
    require("RPATH" not in text and "RUNPATH" not in text and "TEXTREL" not in text,
            "unexpected library paths or relocations")
    versions = sorted(set(re.findall(r"GLIBC_[\d.]+", text)))
    if arm:
        # Startup object's local STT_FILE names can otherwise embed the
        # workstation sysroot. Keep only the dynamic (public) symbol table.
        require(not re.search(rb"/mnt/[a-z]/|/home/|[A-Za-z]:[\\/]Users[\\/]",
                              lib.read_bytes()), "host path in AArch64 artifact")
        require(versions and all(tuple(map(int,x[6:].split("."))) <= (2,17)
                                 for x in versions), "unexpected glibc dependency")
        # The Ubuntu AArch64 toolchain resolves __stack_chk_guard in ld.so.
        needed = sorted(re.findall(r"Shared library: \[([^\]]+)\]", text))
        require(needed in (["libc.so.6"], ["ld-linux-aarch64.so.1","libc.so.6"]),
                "unexpected dependencies: " + str(needed))
    syms = run(["readelf", "--dyn-syms", "--wide", lib])
    require(all(line.rstrip().endswith("@@CNS3_MAPS_R76")
                for line in syms.splitlines() if " FUNC " in line and
                " GLOBAL " in line and " UND " not in line), "incorrect release symbol version")
    exports = {line.split()[7].split("@")[0] for line in syms.splitlines()
               if " FUNC " in line and " GLOBAL " in line and " UND " not in line}
    require(exports == EXPORTS, "unexpected API exports: " + str(exports ^ EXPORTS))
    require(not re.search(r"\b(?:open|socket|connect|dlopen|ioctl|system|execve|fork)@",
                          syms), "unexpected external IO")
    return dict(sha256=digest(lib), size=lib.stat().st_size, glibc=versions,
                soname=lib.name, needed=needed if arm else None)


def build(folder, v, spec, mode, cross=None):
    out = folder / v / mode
    out.mkdir(parents=True, exist_ok=True)
    ident = identity(v, spec)
    (out/"build_identity.h").write_text(
        "#define MAPS_BUILD_IDENTITY {" + ", ".join(map(json.dumps, ident)) + "}\n",
        encoding="ascii")
    cc, env = cross or (["gcc"], None)
    lib = out / ("libcns3-maps-" + v + ".so")
    flags = CFLAGS + (ASAN if mode == "asan" else [])
    sources = SRC
    if cross:
        sources = []
        for src in SRC:
            obj = out/(Path(src).stem + ".o")
            run(cc + flags + ["-fPIC", "-I" + str(out), "-c", src, "-o", obj], env)
            sources.append(obj)
    run(cc + flags + (["-Wl,--strip-all"] if cross else []) +
        ["-fPIC", "-shared", "-I" + str(out), *sources,
        "-Wl,-z,relro,-z,now,-z,defs", "-Wl,--version-script=maps/src/exports.map",
        "-Wl,-soname,"+lib.name, "-o", lib], env)
    info = inspect(lib, bool(cross))
    if not cross:
        run(cc + flags + ["-no-pie", "maps/tests/test_maps.c", lib, "-Wl,-rpath,$ORIGIN",
                          "-o", out/"test-maps"])
    return out, info


def arm_test(folder, v, cross, python):
    # Reuse the exact five .o files passed to the shared library linker.
    out = folder/v/"aarch64"
    cc, env = cross
    objects = [out/(Path(s).stem + ".o") for s in SRC]
    exe = out/"arm-test.static"
    raw = out/"arm-test.bin"
    run(cc + CFLAGS + ["-I" + str(out), "-nostdlib", "-static", "-no-pie",
         "-ffreestanding", "-fno-builtin", "-Wl,-T,maps/tests/arm_test.ld,--build-id=none",
         "maps/tests/arm_replay.c", *objects, "-o", exe], env)
    objcopy = run(cc + ["-print-prog-name=objcopy"],env).strip()
    run([objcopy, "-O","binary",exe,raw],env)
    return json.loads(run([python,"-B","maps/tests/arm_check.py",folder.name,v,digest(raw)]))


def sample_args(name):
    if name == "recovery":
        return "numbered", ["--gap"]
    if name == "timed_recovery":
        return "numbered", ["--timed-gap"]
    return name, []


def qemu_test(folder, v, profiles, row, cross, args):
    """Run an ARM64 Linux client against the actual versioned DSO, with no OEM code."""
    cc, env = cross
    root = args.arm_sysroot or (args.toolroot/"usr/aarch64-linux-gnu"
                               if args.toolroot else Path("/usr/aarch64-linux-gnu"))
    root = root.resolve(strict=True)
    loader = root/"lib/ld-linux-aarch64.so.1"
    require(loader.is_file(), "missing ARM64 libc loader; specify --arm-sysroot")
    dest = folder/v/"aarch64"
    parent = Path("maps/release")/v if args.qemu_published else dest
    lib = parent/row["aarch64"]["soname"]
    checksum = row["aarch64"]["sha256"]
    require(digest(lib)==checksum, "selected .so differs from this build")
    client = dest/"test-linux"
    run(cc + CFLAGS + ["-no-pie","maps/tests/test_maps.c",lib,"-o",client],env)
    # Explicitly run the toolchain's ARM64 loader, keeping the search path
    # limited to the selected R76 directory and the compiler's runtime.
    cmd = [args.qemu, "-L", root, loader, "--inhibit-cache", "--library-path",
           str(parent) + ":" + str(root/"lib")]
    clean = {k:val for k,val in os.environ.items() if not k.startswith(("LD_", "QEMU_"))}
    resolved = run(cmd + ["--list",client],clean)
    require((lib.name + " => " + str(lib) + " (") in resolved,
            "unexpected .so selected by ARM64 loader:\n"+resolved)
    rejected = []
    for other, alt in profiles.items():
        if other != v:
            check = json.loads(run(cmd + [client,"--mismatch","-","-",*identity(other,alt)],clean))
            require(check["profile_rejected_before_claim"], "wrong target accepted on ARM64")
            rejected.append(other)
    hashes = {}
    for name, expected in row["replay"].items():
        sample, extra = sample_args(name)
        capture = dest/("linux-"+name+".ts")
        stats = json.loads(run(cmd + [client,folder/(sample+".dat"),capture,folder/"wrong.dat",
                                       *identity(v,profiles[v]),*extra],clean))
        fields = {k:n for k,n in expected.items() if k not in
                  ("transport","identical_decoded_frames","decoded_pixel_sequence_sha256")}
        require(stats == fields, "ARM64 Linux lifecycle differed: "+name)
        require(capture.read_bytes()==(folder/v/"host"/(name+".ts")).read_bytes(),
                "ARM64 Linux TS bytes differed: "+name)
        hashes[name] = digest(capture)
    require(digest(lib)==checksum, "library changed during replay")
    return dict(so_sha256=checksum, ts_sha256=hashes, rejected_profiles=rejected,
                host_statistics_match=True, loader_selection_checked=True)


def static_tests(folder):
    results = {}
    for name, sources in (("coordinator", ["maps/src/cns3_output_session.c",
                                           "maps/tests/test_output_session.c"]),
                          ("queue", ["maps/src/cns3_output_session.c","maps/src/cns3_avb_queue.c",
                                     "maps/tests/test_queue.c"]),
                          ("video", ["maps/src/video.c", "maps/tests/test_video.c"])):
        exe = folder/("test-" + name)
        run(["gcc", *CFLAGS, *ASAN, "-no-pie", *sources, "-o", exe])
        info = json.loads(run([exe]).strip().splitlines()[-1])
        require(info["passed"] > 0, "no tests executed: "+name)
        results[name] = info["passed"]
    return results


def prepare(folder):
    media.make(folder/"numbered.h264", 90, 1010, 376)
    media.make(folder/"wrong.h264", 3, 1024, 384)
    media.pack_input(folder/"wrong.h264", folder/"wrong.dat", 3)
    fixtures = {}
    for name, path, count in (("numbered", folder/"numbered.h264", 90),
                              ("fixture",Path("tests/fixture.h264"),60)):
        media.pack_input(path, folder/(name+".dat"), count)
        fixtures[name] = media.frame_hashes(path, count)
        require(len(set(fixtures[name])) == count, "expected different decoded frames")
    fixtures["recovery"] = fixtures["numbered"][:13] + fixtures["numbered"][30:]
    fixtures["timed_recovery"] = fixtures["recovery"]
    return fixtures


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--inputs", type=Path, help="local version -> {manifest,root} pairs, never published")
    cli.add_argument("--aarch64", action="store_true", help="cross-build with AARCH64_CC or --toolroot")
    cli.add_argument("--toolroot", type=Path, help="optional unpacked Ubuntu GCC 9 AArch64 sysroot")
    cli.add_argument("--arm-replay", metavar="PYTHON",
                     help="optional Python with Unicorn: CPU replay of our AArch64 objects only")
    cli.add_argument("--qemu", metavar="QEMU_AARCH64",
                     help="optional Linux user-mode QEMU: run the actual AArch64 shared library")
    cli.add_argument("--arm-sysroot", type=Path, help="QEMU runtime prefix containing lib/ld-linux-aarch64.so.1")
    cli.add_argument("--qemu-published", action="store_true",
                     help="select published .so files for QEMU; must be identical to this build")
    cli.add_argument("--tag", default="r76", help="new results under build/maps/<tag>")
    args = cli.parse_args()
    require(sys.platform.startswith("linux") and sys.maxsize > 2**32 and not sys.flags.optimize,
            "use 64-bit Linux / WSL and normal Python (no -O)")
    require(re.fullmatch("[a-zA-Z0-9][a-zA-Z0-9_-]{0,48}",args.tag), "bad tag")
    os.environ.update(LC_ALL="C", ASAN_OPTIONS="detect_leaks=1:abort_on_error=1",
                      UBSAN_OPTIONS="halt_on_error=1:print_stacktrace=1")
    os.chdir(ROOT)
    profiles = load()
    require(not args.toolroot or args.aarch64, "--toolroot needs --aarch64")
    require(not args.arm_replay or args.aarch64, "--arm-replay needs --aarch64")
    require(not args.qemu or args.aarch64, "--qemu needs --aarch64")
    require(args.qemu or not (args.arm_sysroot or args.qemu_published),
            "--arm-sysroot and --qemu-published need --qemu")
    cross = toolchain(args.toolroot) if args.aarch64 else None
    folder = Path("build/maps") / args.tag
    folder.mkdir(parents=True, exist_ok=False)
    report = {"scope":"R76 test host + synthetic queue and native ownership callbacks",
              "head_unit_connected":False, "phone_negotiation":False, "installed":False,
              "visible_cluster_validated":False, "target_linux_so_loaded":False,
              "aarch64_objects_emulated":bool(args.arm_replay),
              "aarch64_linux_so_emulated":bool(args.qemu),
              "stock_files_executed":False, "targets":{}, "stock_identities":None,
              "source_sha256":sources()}
    if args.inputs:
        report["stock_identities"] = check_matrix(read_json(args.inputs))
        print("PASS: 3 original manifests, 27 component hashes, 12 cross checks", flush=True)
    if args.qemu:
        report["qemu"] = run([args.qemu,"--version"]).splitlines()[0]
        require("qemu-aarch64" in report["qemu"], "expected QEMU AArch64 user mode")
    report["sanitized_regression_cases"] = static_tests(folder)
    print("PASS:", report["sanitized_regression_cases"], flush=True)
    fixtures = prepare(folder)
    for v, spec in profiles.items():
        row = {"replay":{}, "rejected_profiles":[]}
        report["targets"][v] = row
        if cross:
            _, row["aarch64"] = build(folder, v, spec, "aarch64", cross)
        for mode in ("host", "asan"):
            dest, _ = build(folder, v, spec, mode)
            exe = dest/"test-maps"
            for other, alt in profiles.items():
                if other == v:
                    continue
                response = json.loads(run([exe, "--mismatch", "-", "-", *identity(other,alt)]))
                require(response["profile_rejected_before_claim"], "wrong target accepted")
                if mode == "host":
                    row["rejected_profiles"].append(other)
            for name, hashes in fixtures.items():
                ts = dest/(name+".ts")
                sample, extra = sample_args(name)
                result = json.loads(run([exe,folder/(sample+".dat"),ts,folder/"wrong.dat",
                                         *identity(v,spec), *extra]))
                require(result["version"] == v and result["cases"] > 0, "wrong version")
                result["transport"] = media.transport(ts, result)
                decoded = media.frame_hashes(ts,len(hashes))
                require(hashes==decoded, v+": pixel content or order mismatch")
                result["decoded_pixel_sequence_sha256"] = sha256(
                    b"".join(bytes.fromhex(h) for h in decoded)).hexdigest()
                result["identical_decoded_frames"] = len(decoded)
                if mode == "host":
                    row["replay"][name] = result
                    dump(dest/(name+".json"), result)
                else:
                    require(row["replay"][name] == result, "sanitized replay differed")
                print(v, mode, name, result["frames"], "frames,", result["queued"],
                      "groups, exact pixel match, restored (mock)", flush=True)
        row["sanitizer_matches_host"] = True
        if args.arm_replay:
            row["aarch64_objects_ts_sha256"] = arm_test(folder,v,cross,args.arm_replay)
            require(row["aarch64_objects_ts_sha256"] ==
                    {k:t["transport"]["sha256"] for k,t in row["replay"].items()},
                    "ARM output mismatch")
            print(v, "AArch64 objects: four TS captures match host bytes", flush=True)
        if args.qemu:
            row["qemu_linux"] = qemu_test(folder,v,profiles,row,cross,args)
            print(v, "AArch64 Linux .so: loader, wrong profiles, lifecycle and four TS captures passed",
                  flush=True)
    for name in fixtures:
        require(len({r["replay"][name]["transport"]["sha256"]
                     for r in report["targets"].values()}) == 1, "transport output diverged")
    if cross:
        require(len({r["aarch64"]["sha256"] for r in report["targets"].values()}) == 3,
                "expected three version-bound libraries")
    require(sources() == report["source_sha256"], "source changed during test")
    report["status"] = "PASS"
    report["compiler"] = run(["gcc", "-dumpfullversion"]).strip()
    report["cross_compiler"] = run(cross[0]+["-dumpfullversion"], cross[1]).strip() if cross else None
    report["ffmpeg"] = media.codec("ffmpeg","-version").decode().splitlines()[0].split(" Copyright")[0]
    dump(folder/"validation.json",report)
    print("PASS:",folder/"validation.json")


if __name__ == "__main__":
    main()
