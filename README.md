# CNS3 CarPlay Maps · 320

**R76**　｜　Windows 网络安装与校验　｜　Linux AArch64 桥接库　｜　[MIT](LICENSE)

面向 **CNS3 + 320 仪表**。桥接库负责处理 CarPlay 导航副屏视频、切换输出和恢复原画面。Windows 客户端可按宿主许可安装桥接库；也可单独核对开发包与固件版本。

**[下载 Windows 网络安装器（三版自动匹配）](https://github.com/omonob/CNS3-CarPlay-Maps/releases/download/R76/CNS3-CarPlay-Maps-320-Network.zip)** · [网络包校验值](https://github.com/omonob/CNS3-CarPlay-Maps/releases/download/R76/SHA256SUMS-Network.txt) · [操作说明](https://github.com/omonob/CNS3-CarPlay-Maps/tree/main/installer)

> **必须由车机端宿主确认。** 网络版不包含宿主，当前没有已确认接入本项目安装协议的实机宿主。只有 SSH 权限时，安装器会停止，不写入安装文件。宿主还需提供手机协商后的副屏视频、页面状态与 AVB 输出；收到安装回执不等于仪表已出图。

## 一键网络安装

1. 下载文件名带 **Network** 的 ZIP，核对 SHA-256，完整解压，双击 **CNS3-Install.exe**。不是原有的 `CNS3-Preflight.exe`。
2. 确认车机 IP（默认 `192.168.1.4`）、SSH 端口（默认 `22`）和账号，输入密码。可保留“自动匹配”，也可限定单个版本。
3. 点 **一键安装**，首次连接先核对主机指纹。宿主确认版本与授权后才传输；回执和实际安装副本回读相符才报告成功。**检查连接** 始终只读。

![Windows 端网络安装器](https://raw.githubusercontent.com/omonob/CNS3-CarPlay-Maps/main/installer/preview.png)

[全部发布附件](https://github.com/omonob/CNS3-CarPlay-Maps/releases/tag/R76) · [安装协议](https://github.com/omonob/CNS3-CarPlay-Maps/blob/main/installer/HOST.md) · [文件校验工具](preflight/README.md) · [接入与复现](maps/README.md) · [C 接口](maps/include/cns3_maps.h)

## 选择版本与下载

| 对外版本 | 内部 MU | Release / PackageVersion | 网络安装器 | 开发库与文件校验 |
|:---|:---|:---|:---|:---|
| **0436** | 0463 | `CNS3_CN_VWMQB_P4630J` / `463.0.1` | [0436 网络版](https://github.com/omonob/CNS3-CarPlay-Maps/releases/download/R76/CNS3-CarPlay-Maps-0436-MU0463-320-Network.zip) | [0436 开发包](https://github.com/omonob/CNS3-CarPlay-Maps/releases/download/R76/CNS3-CarPlay-Maps-0436-MU0463-320-aarch64.zip) |
| **0916** | 0916 | `CNS3_CN_VWMQB_P9160J` / `916.0.3` | [0916 网络版](https://github.com/omonob/CNS3-CarPlay-Maps/releases/download/R76/CNS3-CarPlay-Maps-0916-320-Network.zip) | [0916 开发包](https://github.com/omonob/CNS3-CarPlay-Maps/releases/download/R76/CNS3-CarPlay-Maps-0916-320-aarch64.zip) |
| **0919** | 0919 | `CNS3_CN_VWMQB_P9190J` / `919.0.2` | [0919 网络版](https://github.com/omonob/CNS3-CarPlay-Maps/releases/download/R76/CNS3-CarPlay-Maps-0919-320-Network.zip) | [0919 开发包](https://github.com/omonob/CNS3-CarPlay-Maps/releases/download/R76/CNS3-CarPlay-Maps-0919-320-aarch64.zip) |

[原始桥接库 SDK](https://github.com/omonob/CNS3-CarPlay-Maps/releases/download/R76/CNS3-CarPlay-Maps-320-SDK.zip) · [开发包及 SDK 校验值](https://github.com/omonob/CNS3-CarPlay-Maps/releases/download/R76/SHA256SUMS.txt)

0436 和 0463 是同一目标。0916 与 0919 的九项应用组件中有六项相同，但并非同一个版本。使用与实际固件相匹配的库，不要改名混用。入口参数是 type 111、1010 × 376、最高 30 fps；1024 × 384 是物理栅格，不是编码尺寸。

## 只检查本地文件（开发包）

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

- 网络版：在本机用临时 SSH/SFTP 服务与模拟宿主完成 [47 项传输测试](https://github.com/omonob/CNS3-CarPlay-Maps/blob/main/installer/verification.json)。其中 31 项没有创建远程文件。未在真实车机安装。

- 每版：90 帧编号图与 60 帧原样本逐帧像素一致。删掉第 14 帧后只请求一次关键帧，从源第 31 帧恢复。批量回放与带心跳回放的 73 个预期画面相同，时间线不同。
- 常规主机、ASan/UBSan、ARM64 对象仿真和 QEMU 用户态实际加载的 ARM64 动态库在四个场景中分别输出相同字节。页面确认、输出队列、交接和恢复使用模拟回调。
- 宿主仍要负责手机协商、真实页面反馈与物理 AVB 设备接入。这些回放结果不代表物理仪表已成功显示。

## English

Choose a **Network** ZIP and open `CNS3-Install.exe` on Windows. This client requires an existing authorized host implementing the project's install-v1 protocol. No such host is bundled or confirmed on a physical unit. Without a live grant the client sends no installation file. The original **aarch64** ZIPs contain the file checker `CNS3-Preflight.exe` and a bridge library, not the network client. A working host must also supply negotiated type-111 AVCC frames and display, ownership, recovery and output callbacks. See the [API](maps/include/cns3_maps.h) and [replay tests](maps/release/validation.json).

[第三方及商标说明](THIRD_PARTY_NOTICES.md) · [贡献约定](CONTRIBUTING.md) · [问题反馈](SECURITY.md)
