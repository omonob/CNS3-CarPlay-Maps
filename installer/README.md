# Windows 网络安装器

**R76 · CNS3 / 320 仪表**　[三版自动匹配包](https://github.com/omonob/CNS3-CarPlay-Maps/releases/download/R76/CNS3-CarPlay-Maps-320-Network.zip) · [网络包 SHA-256](https://github.com/omonob/CNS3-CarPlay-Maps/releases/download/R76/SHA256SUMS-Network.txt) · [接收端协议](HOST.md) · [测试记录](verification.json)

这是需要宿主确认的 Windows 客户端。**车机上必须已经有支持本项目 install-v1 协议的宿主应用。** 目前没有确认接入的实机宿主。本工具不会让普通 SSH 账户变成安装接口，不会自行启用服务或写入原厂程序。

![网络安装器初始界面](preview.png)

## 用哪个包

| 目的 | 文件与操作 |
|---|---|
| 一次下载，按宿主选择版本 | [三版自动匹配](https://github.com/omonob/CNS3-CarPlay-Maps/releases/download/R76/CNS3-CarPlay-Maps-320-Network.zip)，默认选“自动匹配” |
| 只允许一版 | [0436（MU 0463）](https://github.com/omonob/CNS3-CarPlay-Maps/releases/download/R76/CNS3-CarPlay-Maps-0436-MU0463-320-Network.zip) · [0916](https://github.com/omonob/CNS3-CarPlay-Maps/releases/download/R76/CNS3-CarPlay-Maps-0916-320-Network.zip) · [0919](https://github.com/omonob/CNS3-CarPlay-Maps/releases/download/R76/CNS3-CarPlay-Maps-0919-320-Network.zip) |
| 只核对解压目录和九个原始组件 | 保留原有 aarch64 包及 [CNS3-Preflight.exe](../preflight/README.md)，它不联网 |

网络包已内置对应的 R76 桥接库，不需要再下载 SDK 或手工选择一个 .so 文件。不要把单个 EXE 从解压目录移出。

## 连接与安装

1. 对照网络包 SHA-256，完整解压后在 Windows 10/11（.NET Framework 4.8）双击 **CNS3-Install.exe**。打开窗口不会连接任何设备。
2. **IP** 默认 `192.168.1.4`，**SSH 端口**默认 `22`。可以修改地址、端口和用户名。请使用已经授权的账号，手动输入密码；不保存密码。仅支持单个局域网 IPv4 地址和本机回环测试。
3. 点 **一键安装** 即可开始。第一次连接时请将 SSH 主机指纹与可信记录比对，一致后再确认。确认只对当前窗口内的同一地址、端口和指纹有效。若变更会断开。密码按次输入。
4. **检查连接** 是可选的只读操作。它验证 SSH/SFTP 和宿主许可，不会上传文件，也不能为下一次安装预先放行。
5. **复制结果** 仅复制版本、阶段、状态码及结果，不含账户、密码、IP、路径、主机指纹或会话标识。

## 读懂结果

| 界面状态 | 代表什么 |
|---|---|
| 未发现宿主 / 等待宿主确认停止 | 无安装授权，未写入。SSH 登录成功不能替代车机侧应用。 |
| 授权过期、撤销或版本不符 | 在打开输出文件前发现时不写入。若传输中撤销，停止提交，尝试清理本次临时文件。 |
| 传输与回读通过 | 暂存文件字节相符。还不能算安装成功。 |
| 已拒绝 / 已回退 | 宿主没有接受这次变更，或报告已回退。 |
| 结果未确认 | 可能已由宿主处理。在宿主端核实后再决定下一步，不要连续点击。停止等待不等于撤回已提交的请求。 |
| 宿主已确认安装 / 已是当前版本 | 宿主回执与这次请求匹配，并且读回副本与桥接库一致。不表示手机已协商成功或真实仪表已经出图。 |

![缺少宿主时的界面示例，使用测试状态渲染](no-host.png)

## 开发者复现

本项目使用 Windows x64、.NET Framework 4.8、Roslyn csc、Python 3、Paramiko 5.0.0。编译示例在安装 Visual Studio 的开发者 PowerShell 中执行。首次添加 `--restore` 可从 NuGet.org 下载清单中缺少的锁定依赖；已有缓存时可以省略。构建过程不安装系统服务。每次选择新的输出目录。

```powershell
python -B installer/build.py --tests --restore --out build/network
.\build\network\auto\tests\Tests.exe unit
python -B installer/test_transport.py build/network
python -B installer/make_dist.py build/network --out build/network-zips
```

- 在终端的 `csc.exe` 不支持 C# 7.3 时，通过 `--csc` 指定 Roslyn 编译器。测试程序和模拟服务不进入网络安装包。
- 47 项传输用例使用临时的本机 SSH/SFTP 服务和内存中的宿主模拟。31 项在文件创建前停止或只读完成，包括未确认主机指纹、宿主缺失、拒绝、跨版以及提交前授权消失。其余覆盖获准传输、传输故障、回执异常、回退与最终读回。没有对实车执行安装。
- 初始 R76 标签和原始桥接库的 SHA-256 保持不变。网络客户端是后续增加的独立附件，源码位于当前仓库的 `installer/`。需要重建网络版时请以包含本目录的提交为准。
- [包内第三方依赖与许可](NOTICES.md) · [NuGet 锁定清单](dependencies.json) · [宿主接入说明](HOST.md)
