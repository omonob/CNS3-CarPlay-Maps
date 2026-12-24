# CNS3 CarPlay Maps · 320

**R76**　｜　Windows 图形校验工具　｜　Linux AArch64 桥接库　｜　[MIT](LICENSE)

面向 **CNS3 + 320 仪表**。在 Windows 上即可核对发布包和固件版本；开发者可以用 C 接口处理 CarPlay 导航副屏视频、切换输出和恢复原画面。

**R76 不直接安装到车机。** 让地图出现在仪表上，还需要车机端的宿主程序提供已协商的视频流、真实页面状态和 AVB 输出。校验通过只代表文件匹配。

[下载 R76](https://github.com/omonob/CNS3-CarPlay-Maps/releases/tag/R76) · [图形工具](preflight/README.md) · [接入与复现](maps/README.md) · [C 接口](maps/include/cns3_maps.h) · [回放报告](maps/release/validation.json)

## 选择版本与下载

| 对外版本 | 内部 MU | Release / PackageVersion | 单版包（含校验工具） |
|:---|:---|:---|:---|
| **0436** | 0463 | `CNS3_CN_VWMQB_P4630J` / `463.0.1` | [0436 ZIP](https://github.com/omonob/CNS3-CarPlay-Maps/releases/download/R76/CNS3-CarPlay-Maps-0436-MU0463-320-aarch64.zip) |
| **0916** | 0916 | `CNS3_CN_VWMQB_P9160J` / `916.0.3` | [0916 ZIP](https://github.com/omonob/CNS3-CarPlay-Maps/releases/download/R76/CNS3-CarPlay-Maps-0916-320-aarch64.zip) |
| **0919** | 0919 | `CNS3_CN_VWMQB_P9190J` / `919.0.2` | [0919 ZIP](https://github.com/omonob/CNS3-CarPlay-Maps/releases/download/R76/CNS3-CarPlay-Maps-0919-320-aarch64.zip) |

[三版开发包 / SDK](https://github.com/omonob/CNS3-CarPlay-Maps/releases/download/R76/CNS3-CarPlay-Maps-320-SDK.zip) · [下载文件 SHA-256](https://github.com/omonob/CNS3-CarPlay-Maps/releases/download/R76/SHA256SUMS.txt)

0436 和 0463 是同一目标。0916 与 0919 的九项应用组件中有六项相同，但并非同一个版本。使用与实际固件相匹配的库，不要改名混用。入口参数是 type 111、1010 × 376、最高 30 fps；1024 × 384 是物理栅格，不是编码尺寸。

## Windows 快速检查

1. 对照发布页的 SHA-256，完整解压对应的单版 ZIP，双击 `CNS3-Preflight.exe`。无需管理员权限。
2. 程序自动检查列出的 14 个文件。若只有发布包，清单和组件两项会显示为可选，不会误报为已匹配。
3. 如果已有原始资料，点击 **选择清单** 指向 `Meta/main.mnf`，再点 **选择目录** 选择直接包含 `usr` 的提取目录。可以用 **复制摘要** 反馈结果，不会附带本机路径。

![0919 校验工具：清单和九个组件匹配，宿主仍待接入](preflight/preview.png)

## 开发与测试

宿主传入 type 111 的 AVCC 数据，桥接库选择副屏并封装为 MPEG-TS，每组 6 个 TS 包，合计 1128 字节。库本身不提供设备接入端点。详见[回调和退出顺序](maps/README.md)。

1. 单独链接：选择对应版本，按包内说明核对，再用 `include/` 和 `lib/` 接入已有宿主。一次只链接一个版本。
2. 阅读源码或复现实验：使用 SDK 或仓库源码。检查桥接库发布文件只需 Python 3.8+，不需要车机文件。
3. 想验证视频：Linux / WSL 上安装 GCC、ASan/UBSan、GNU readelf、FFmpeg（libx264）和 ffprobe 后，在根目录运行下述第二条命令。重跑时使用新标签。

```sh
python3 -B maps/check_release.py
python3 -B maps/run.py --tag first
```

回放结果在 `build/maps/first/`。按版本查看 `host/numbered.ts` 和 `host/timed_recovery.ts`，比较正常回放与断流后的表现。重建四个发布包：`python3 -B tools/build_packages.py`。

## 已验证和未覆盖的范围

- 每版：90 帧编号图与 60 帧原样本逐帧像素一致。删掉第 14 帧后只请求一次关键帧，从源第 31 帧恢复。批量回放与带心跳回放的 73 个预期画面相同，时间线不同。
- 常规主机、ASan/UBSan、ARM64 对象仿真和 QEMU 用户态实际加载的 ARM64 动态库在四个场景中分别输出相同字节。页面确认、输出队列、交接和恢复使用模拟回调。
- 宿主仍要负责手机协商、真实页面反馈与物理 AVB 设备接入。这些回放结果不代表物理仪表已成功显示。

## English

Each single-version ZIP includes the Windows file checker and an ARM64 bridge library. Extract the ZIP and open `CNS3-Preflight.exe`. Checking the package or matching the nine components does not install anything. A host must supply type-111 AVCC frames and the display, ownership, recovery and output callbacks. The three ARM64 libraries were exercised under Linux user-mode emulation with synthetic video and a memory-only output queue. See the [API](maps/include/cns3_maps.h) and [test results](maps/release/validation.json).

[第三方及商标说明](THIRD_PARTY_NOTICES.md) · [贡献约定](CONTRIBUTING.md) · [问题反馈](SECURITY.md)
