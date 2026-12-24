#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Compile the Windows checker; writes only under build/. No dependencies are fetched."""
import argparse
import os
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import build_packages as packages


def compile_program(csc, out, tests=False):
    files = packages.approved_files()
    pins = packages.profile_data(files)
    out = Path(out).resolve()
    if (ROOT / "build").resolve() not in out.parents:
        raise ValueError("select a new directory inside build")
    out.mkdir(exist_ok=False, parents=True)
    resource = out / "profiles.txt"
    resource.write_bytes(pins)
    gui = out / ("CheckTests.exe" if tests else packages.UI)
    target = "exe" if tests else "winexe"
    entry = "CheckTests" if tests else "Program"
    framework = Path(os.environ["WINDIR"]) / "Microsoft.NET/Framework64/v4.0.30319"
    if not (framework / "mscorlib.dll").is_file():
        raise OSError("install .NET Framework 4.8 on 64-bit Windows")
    refs = ("mscorlib", "System", "System.Core", "System.Drawing", "System.Windows.Forms")
    args = [str(csc), "/nologo", "/noconfig", "/nostdlib+", "/langversion:7.3",
            "/optimize+", "/deterministic+", "/debug-", "/platform:anycpu", "/utf8output",
            "/warn:4", "/warnaserror+", "/codepage:65001", "/target:" + target,
            "/main:Cns3.Preflight." + entry, "/win32manifest:preflight/app.manifest",
            "/out:" + str(gui), "/resource:" + str(resource) + ",CNS3.Profiles",
            *["/reference:" + str(framework / (name + ".dll")) for name in refs],
            "preflight/Check.cs", "preflight/Window.cs"]
    if tests:
        args.append("preflight/CheckTests.cs")
    subprocess.run(args, check=True, cwd=str(ROOT))
    data = gui.read_bytes()
    packages.expect(data.startswith(b"MZ") and data.count(pins) == 1, "missing embedded inputs")
    print(gui.name + "  " + packages.sha(data))
    return gui


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--csc", default="csc.exe", help="Roslyn C# compiler path")
    parser.add_argument("--out", type=Path, default=ROOT / "build/ui")
    parser.add_argument("--tests", action="store_true", help="also build the regression driver")
    opt = parser.parse_args()
    compile_program(opt.csc, opt.out)
    if opt.tests:
        compile_program(opt.csc, opt.out / "tests", True)
