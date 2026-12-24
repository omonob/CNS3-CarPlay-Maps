# Windows 安装前检查 · R76

单版 ZIP 内的 **CNS3-Preflight.exe** 是图形校验工具，不是安装器。适用环境为 Windows 10 / 11、.NET Framework 4.8，无需 Python 或管理员权限。

## 车主与测试人员

1. 先对照发布页 `SHA256SUMS.txt` 校验 ZIP。例如在下载目录打开 PowerShell，执行 `Get-FileHash -Algorithm SHA256 .\CNS3-CarPlay-Maps-0919-320-aarch64.zip`。
2. 完整解压单版 ZIP，双击 `CNS3-Preflight.exe`。如果从 SDK 中启动，请点 **选择发布包**，选择已解压的单版目录，不要选 SDK 目录。
3. 工具自动核对 14 个清单条目。**14/14 不等于可以安装。** 这一步核对发布包中的开发库、说明、接口、版本资料、校验工具和测试记录。
4. 有原始固件资料时，可点 **选择清单** 选择 `Meta/main.mnf`，再点 **选择目录** 选择同版已提取的系统目录。该目录的下一层应该是 `usr`，不要选到 `usr` 里面。
5. **复制摘要** 只复制版本和结果，不包含本地路径。**清空选择** 取消所选的两个输入，不删除文件。换包会清空上一个版本的选择。

![0919 界面示例](preview.png)

| 显示 | 含义 | 处理 |
|---|---|---|
| 可选／未选择 | 没有提供这一项 | 仅依据已检查部分判断 |
| 文件缺失或不符 | 未完整解压、包不匹配或内容变化 | 对照下载摘要并重新解压原始文件 |
| 清单属于另一版 | 所选主清单对应的内部 MU 与当前包不同 | 0436 对应 MU 0463；其余版本按表选择 |
| 6 / 9 项匹配 | 0916 和 0919 有六个共用组件 | 核对当次选用的系统目录，不按通过处理 |
| 9 / 9 项匹配 | 九个指定组件与当前版本的摘要一致 | 还要看主清单和宿主条件 |
| 仍需接入宿主 | 本版不包含车机端的加载程序 | 只可用于开发、回放和文件核对，不要覆盖原厂程序 |

程序不请求账号、密码或 IP，不建立网络连接、不上传数据、不执行选中的程序。所选输入应位于本地普通目录，不使用共享路径或目录链接。程序不生成运行日志，不记忆所选目录。复制到剪贴板需由用户主动点击。

## 核验与重建

`SHA256SUMS.txt` 列出除该清单自身之外的所有发布文件。工具内置三版发布内容清单的摘要（不含校验器自身），先比对认可的清单，再读取清单对应的文件。**这不是数字签名**：下载时仍应从可信发布页核对外层 ZIP 的摘要。工具不检查目录里清单之外的其他文件。

编译需要 64 位 Windows、Python 3.8+、.NET Framework 4.8 和支持 C# 7.3 与确定性编译的 Roslyn。以下命令都在源码根目录运行，输出到新建的 `build/` 子目录。

```powershell
python -B preflight/build_ui.py --csc csc.exe --tests
Get-FileHash -Algorithm SHA256 .\build\ui\CNS3-Preflight.exe
Get-FileHash -Algorithm SHA256 .\preflight\CNS3-Preflight.exe
python -B tools/build_packages.py
python -B preflight/test_packages.py
```

发行用构建采用 Roslyn 4.14。可以使用 `--csc` 指定编译器完整路径。工具链差异可能造成不同的文件摘要。如果更改了包内内容，需先重建并审查工具，更新 `preflight/SHA256SUMS`，再打包；普通构建不会改写仓库内文件。

回归驱动只调用本次编译的 [CheckTests](CheckTests.cs)，不启动 ZIP 内程序。它在 `build/` 的独立目录中测试文件损坏、重新计算错误清单、重复项、目录越界、输入不完整和恢复正常文件。若有自己的三个版本样本，按[开发说明](../maps/README.md)准备本地输入文件，另执行：

```powershell
python -B preflight/test_packages.py --inputs ..\inputs.local.json
```

这会加入每版原始主清单与组件目录的正向核对、错误主清单与错误目录的交叉核对。不要提交本地配置、原厂文件或路径。

[返回首页](../README.md) · [检查逻辑](Check.cs) · [窗口](Window.cs) · [图形工具清单](SHA256SUMS)
