#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Build R76 development archives. Never walk the working directory or Git history."""
import argparse
import hashlib
import io
import json
from pathlib import Path, PurePosixPath
import re
import subprocess
import sys
import zipfile

ROOT = Path(__file__).resolve().parents[1]
PREFIX = "CNS3-CarPlay-Maps-"
VERSIONS = {"0436": "0463", "0916": "0916", "0919": "0919"}
SUMS = "SHA256SUMS.txt"
MANIFEST = "maps/release/SHA256SUMS"
DOCS = (
    "README.md", "CONTRIBUTING.md", "LICENSE", "THIRD_PARTY_NOTICES.md",
    "SECURITY.md", ".gitattributes", ".gitignore", "tools/build_packages.py"
)
UI = "CNS3-Preflight.exe"
UI_SOURCE = ("preflight/Check.cs", "preflight/Window.cs", "preflight/app.manifest",
             "preflight/README.md", "preflight/build_ui.py", "preflight/CheckTests.cs",
             "preflight/test_packages.py", "preflight/preview.png")
HEADERS = ("cns3_avb_queue.h", "cns3_maps.h", "cns3_maps_ring.h", "cns3_output_session.h")


def expect(test, message):
    if not test:
        raise ValueError(message)


def sha(data):
    return hashlib.sha256(data).hexdigest()


def json_bytes(row):
    return (json.dumps(row, indent=2, ensure_ascii=False, sort_keys=True) + "\n").encode("utf-8")


def sums(files):
    return "".join(sha(files[p]) + "  " + p + "\n" for p in sorted(files)).encode("ascii")


def safe(name):
    expect(re.fullmatch(r"[A-Za-z0-9._-]+(?:/[A-Za-z0-9._-]+)*", name) and
           all(v not in (".", "..", ".git") for v in name.split("/")), "unsafe entry name")
    return PurePosixPath(name)


def read(name):
    p = ROOT / safe(name)
    expect(p.is_file() and p.resolve() == p, "missing file or link: " + name)
    return p.read_bytes()


def approved_files():
    fixed = {"maps/README.md", "maps/check_release.py", "maps/profiles.py", "maps/run.py",
             "maps/profiles/index.json", "maps/release/validation.json",
             "source/altscreen_frame_protocol.h", "tests/fixture.h264"}
    fixed.update("maps/include/" + h for h in HEADERS)
    fixed.update("maps/src/" + f for f in ("cns3_avb_queue.c", "cns3_output_session.c",
                 "exports.map", "maps.c", "mux.c", "video.c", "video.h"))
    fixed.update("maps/tests/" + f for f in ("arm_check.py", "arm_replay.c", "arm_test.ld",
                 "bench.h", "fake_queue.h", "media.py", "test_maps.c", "test_output_session.c",
                 "test_queue.c", "test_video.c"))
    for v in VERSIONS:
        fixed.add("maps/profiles/" + v + ".sha256")
        fixed.add("maps/release/{0}/libcns3-maps-{0}.so".format(v))
    payload = {p: read(p) for p in sorted(fixed)}
    manifest = read(MANIFEST)
    expect(manifest.decode("ascii").splitlines() == sums(payload).decode("ascii").splitlines(),
           "the R76 manifest is incomplete, changed or contains unapproved names")
    payload[MANIFEST] = manifest
    payload.update({p: read(p) for p in DOCS})
    return payload


def compress(name, files):
    expect(SUMS not in files and len(files) == len(set(p.casefold() for p in files)),
           "duplicate archive name")
    entries = dict(files)
    entries[SUMS] = sums(files)
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w") as z:
        for path, data in sorted(entries.items()):
            info = zipfile.ZipInfo(str(safe(name + "/" + path)), (2026, 12, 24, 0, 0, 0))
            info.create_system = 3
            info.external_attr = 0o100644 << 16
            z.writestr(info, data, compress_type=zipfile.ZIP_DEFLATED, compresslevel=9)
    with zipfile.ZipFile(buf) as z:
        expect(z.testzip() is None and len(z.infolist()) == len(entries), "archive CRC error")
        for path, data in entries.items():
            expect(z.read(name + "/" + path) == data, "archive byte mismatch")
    return buf.getvalue()


def edition(files, v):
    info = json.loads(files["maps/profiles/index.json"])
    profile = info["targets"][v]
    expect(profile["mu"] == VERSIONS[v], "wrong internal version")
    info["targets"] = {v: profile}
    report = json.loads(files["maps/release/validation.json"])
    row = report["targets"][v]
    name = "libcns3-maps-" + v + ".so"
    lib = files["maps/release/" + v + "/" + name]
    expect(sha(lib) == row["aarch64"]["sha256"], "library digest mismatch")
    result = {k: report[k] for k in ("scope", "status", "head_unit_connected", "installed",
              "target_linux_so_loaded", "stock_files_executed", "phone_negotiation",
              "visible_cluster_validated", "sanitized_regression_cases",
              "aarch64_linux_so_emulated", "aarch64_objects_emulated")}
    result.update({"target": v, "verified": report["stock_identities"]["matched"][v],
                   "results": row})
    data = {p: files[p] for p in ("LICENSE", "THIRD_PARTY_NOTICES.md", "SECURITY.md")}
    data.update({"include/" + p: files["maps/include/" + p] for p in HEADERS})
    data["include/altscreen_frame_protocol.h"] = files["source/altscreen_frame_protocol.h"]
    data["lib/" + name] = lib
    data["profile/identity.json"] = json_bytes(info)
    data["profile/" + v + ".sha256"] = files["maps/profiles/" + v + ".sha256"]
    data["evidence/verification.json"] = json_bytes(result)
    data["README.md"] = f"""# CNS3 CarPlay Maps R76 · {v} · 320

适用：**{v}（内部 MU {profile['mu']}）**，{profile['release']} / {profile['package']}。
Linux AArch64，C ABI 1。附带 Windows 图形校验工具。开发库，不是刷机包。

## 快速开始

1. 先将下载的 ZIP 与发布页的 SHA-256 对照，再完整解压。不要从压缩包内直接运行程序。
2. Windows 10/11（.NET Framework 4.8）双击 CNS3-Preflight.exe，自动校验本版 14 个文件。
3. 如有原始版本资料，可选取 Meta/main.mnf 和含 usr 的提取目录，分别确认版本与九个组件。
4. 匹配成功只说明文件相符。尚缺能调用此库的宿主；工具不会登录、联网、替换文件或安装。
   需要反馈时点击“复制摘要”，只包含版本、检查结论和计数，不包含个人路径。

- 库：[lib/{name}](lib/{name})。SHA-256：{sha(lib)}
- 版本：[目标清单](profile/identity.json) · [组件摘要](profile/{v}.sha256)
- 开发：[入口](include/cns3_maps.h) · [验证记录](evidence/verification.json)
- 许可：[MIT](LICENSE) · [第三方声明](THIRD_PARTY_NOTICES.md)

## 核对与使用

1. 解压后也可在本目录运行 sha256sum -c SHA256SUMS.txt；
   Windows 可用 Get-FileHash -Algorithm SHA256 .\\lib\\{name} 对照上面的摘要。
2. 核对版本和组件。已有宿主用 -Iinclude 并链接 lib/{name}，不要重命名跨版本使用。
3. 宿主负责手机协商和真实显示、持有、恢复与队列回调。通过 maps_display_request
   获取参数，调用 maps_create、maps_arm 后提交 type 111、1010×376、最高 30 fps 的 AVCC 帧。
   除了 maps_push，宿主还要独立调用 maps_poll，并检查各调用的返回值。
4. 退出时调用 maps_teardown，再用 maps_read_status 分别核对队列释放与输出恢复。
   释放不等于画面已恢复。参考 SDK 中的 maps/README.md 和测试宿主。

回放测试覆盖合成输入、仿真和模拟回调。未执行手机协商、装车或物理仪表显示验证。
The host supplies the negotiated video stream and output callbacks. Not an installer.
""".encode("utf-8")
    return data


def profile_data(files):
    """Embed approved contents except the self-referential GUI and its checksum file."""
    info = json.loads(files["maps/profiles/index.json"])
    lines = []
    for v in VERSIONS:
        t = info["targets"][v]
        target = edition(files, v)
        lines.append("|".join((v, t["mu"], t["release"], t["package"], t["main_mnf_sha256"],
                               t["components_sha256"], sha(target["lib/libcns3-maps-"+v+".so"]),
                               sha(sums(target)))))
    return ("\n".join(lines)+"\n").encode("ascii")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", type=Path, default=ROOT / "build/dist/R76",
                        help="new or empty output directory; existing files are never replaced")
    opt = parser.parse_args()
    dest = opt.out.resolve()
    expect(not dest.exists() or (dest.is_dir() and not any(dest.iterdir())),
           "output directory must be new or empty")
    files = approved_files()
    subprocess.run([sys.executable, "-B", str(ROOT / "maps/check_release.py")],
                   cwd=str(ROOT), check=True)
    files.update({name: read(name) for name in UI_SOURCE})
    gui = read("preflight/" + UI)
    expect(gui.startswith(b"MZ") and gui.count(profile_data(files)) == 1,
           "Windows preflight build missing or out of date")
    ui_hash = read("preflight/SHA256SUMS")
    ui_payload = {p: files[p] for p in UI_SOURCE}
    ui_payload["preflight/" + UI] = gui
    expect(sums(ui_payload) == ui_hash, "preflight checksum mismatch")
    files["preflight/" + UI] = gui
    files["preflight/SHA256SUMS"] = ui_hash
    archives = {}
    for v, mu in VERSIONS.items():
        stem = PREFIX + v + (("-MU" + mu) if v != mu else "") + "-320-aarch64"
        payload = edition(files, v)
        payload[UI] = gui
        archives[stem + ".zip"] = compress(stem, payload)
    stem = PREFIX + "320-SDK"
    archives[stem + ".zip"] = compress(stem, files)
    archives[SUMS] = sums(archives)
    dest.mkdir(parents=True, exist_ok=True)
    for name, blob in sorted(archives.items()):
        with (dest / name).open("xb") as fp:
            fp.write(blob)
        expect((dest / name).read_bytes() == blob, "output check failed: " + name)
        print(name, len(blob), "bytes")


if __name__ == "__main__":
    main()
