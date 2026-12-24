# CNS3 CarPlay Maps R76 · 320 仪表

**这里交付的是可供宿主链接的地图桥接库，不是 U 盘升级包。** 输入是宿主已取得的 CarPlay 导航副屏 H.264 数据。R76 负责选流、检查、封装、输出队列与退出恢复；不接管手机认证、不修改原厂程序。整个回放只使用合成输入和内存设备。

[项目首页](../README.md) · [C 接口](include/cns3_maps.h) · [帧环适配](include/cns3_maps_ring.h) · [测试宿主](tests/bench.h) · [测试结果](release/validation.json) · [SHA-256](release/SHA256SUMS)

## 1. 版本怎么选

| 对外 | 内部 MU | Release / PackageVersion | 独立库 | 校验清单 |
|---|---|---|---|---|
| 0436 | 0463 | `CNS3_CN_VWMQB_P4630J / 463.0.1` | [libcns3-maps-0436.so](release/0436/libcns3-maps-0436.so) | [0436](profiles/0436.sha256) |
| 0916 | 0916 | `CNS3_CN_VWMQB_P9160J / 916.0.3` | [libcns3-maps-0916.so](release/0916/libcns3-maps-0916.so) | [0916](profiles/0916.sha256) |
| 0919 | 0919 | `CNS3_CN_VWMQB_P9190J / 919.0.2` | [libcns3-maps-0919.so](release/0919/libcns3-maps-0919.so) | [0919](profiles/0919.sha256) |

0436 是外部名称，0463 是同一包的内部标识。**不是 0465，也不存在第四份 0463 库。** 版本身份以匹配的原包 `Meta/main.mnf` 的原始字节、MU、Release、PackageVersion 及九个组件摘要为准。[版本索引](profiles/index.json)不含原厂文件。

九项是 SAL、显示管理程序、显示管理库和六个 CarPlay 库。对照结果如下（行是样本，列是目标清单）：

| 匹配项数 | 0436 | 0916 | 0919 |
|---|---:|---:|---:|
| 0436 | 9 | 0 | 0 |
| 0916 | 0 | 9 | 6 |
| 0919 | 0 | 6 | 9 |

0916 与 0919 共用六个 CarPlay 库，但 SAL 和两个显示组件不同。三版使用同一处理代码，分别编译进各自的版本、组件摘要和 SONAME。**不是三套完全不同的视频算法**，也不能靠重命名混用。九项匹配只说明所选组件一致，不代表整机或任意硬件变体等价。

## 2. 方法和参考

- **请求副屏**：`maps_display_request()` 提供给已有的宿主显示接口，目标 320、type 111、1010×376、上限 30 fps，保留物理面板 1024×384 的独立信息。不推测裁切偏移，不把 1024×384 当作编码尺寸。真正的请求和协商由宿主完成。
- **只处理导航**：从最多 64 项的混合流列表中定位唯一 type 111，绑定其连接标识和会话代次。整组没有副屏、出现多个副屏或几何不符就拒绝，不以首项决定。音频和 type 110 不经视频转换；结束非目标流不影响导航。
- **先验证再交接**：解析 avcC、SPS 裁切、PPS 引用及 AVCC 分片头；第一组通过帧头检查的 IDR 到来之前不请求占用输出。只允许顺序的 I/P 分片，拒绝 B 帧、错误参数集和一帧中混入的另一幅画面起始分片。这是封装前检查，不是完整解码。只有同机快照、授权、页面、独占目标和原生产者释放都得到宿主确认后才进入队列。
- **视频路径**：原始 H.264 不重新编码。补全 AUD、IDR 的 SPS/PPS，封装为 PES / MPEG-TS。时间使用 90 kHz；使用以下候选 TS 结构：12.288 Mbit/s，PAT 0、PMT 16、视频 17、独立 PCR 4096；6 × 188 = 1128 字节为一组。这里的参数是本项目输出约定，不是实测仪表兼容结论。
- **丢帧与退出**：序号断档不把 P 帧标成关键帧。请求一次 IDR，跳过依赖帧，遇真实 IDR 重建时间线。同配置重复通知不重开队列；编码参数改变则结束当前代次，要求重新确认。退出先停本方写入并确认释放，再按原始快照恢复并回读。失去所有权时不覆盖第三方状态。

本实现的宿主队列接收 1128 字节 TS，不添加网络层 RTP 头。工程参考只用于核对行为和边界；无第三方包、车机程序或安装流程随本项目分发。

## 3. 重新运行回放测试

在仓库根目录执行。只做发布文件核对需要 Python 3.8+；不会加载库：

```sh
python3 -B maps/check_release.py
# Linux 也可只核对文件摘要
sha256sum -c maps/release/SHA256SUMS
```

### 不需要固件的回放

64 位 Linux / WSL，GCC、标准 Linux 开发头、ASan/UBSan、GNU readelf、Python 3.8+、FFmpeg（含 libx264）和 ffprobe。WSL 也可使用 PATH 中的 ffmpeg.exe / ffprobe.exe。脚本不会下载依赖。每轮用新 tag，不覆盖历史测试。

```sh
python3 -B maps/run.py --tag local01
```

查看 `build/maps/local01/validation.json`，以及例如 `build/maps/local01/0919/host/` 下的 `numbered.ts`、`fixture.ts`、`recovery.ts` 和 `timed_recovery.ts`。前两段是正常视频，后两段故意去掉同一帧。播放 TS 只是在电脑上查看合成视频，不需要连接车机。主机回放直接链接本轮生成的 x86-64 库，使用内存映射的模拟队列；`host` 和 `asan` 目录里的库都不是 AArch64 交付件。

### 自有固件核对与交叉构建

```sh
python3 -B maps/profiles.py 0463 ../inputs/fw0436/Meta/main.mnf ../inputs/fs0436
python3 -B maps/profiles.py 0916 ../inputs/fw0916/Meta/main.mnf ../inputs/fs0916
python3 -B maps/profiles.py 0919 ../inputs/fw0919/Meta/main.mnf ../inputs/fs0919
```

`root` 指有 `usr/bin` 和 `usr/lib` 的已提取目录，不是原盘、设备节点或压缩包。缺文件、错误 MU/包版本、清单字节不符或任一组件摘要不同均返回 3。不要从发布库反填“实测”身份。要一次核对三版，在仓库**以外**创建 `inputs.local.json`，把路径替换成本地实际路径（相对路径以仓库根目录为准）：

```json
{
  "0436": {"manifest": "../inputs/fw0436/Meta/main.mnf", "root": "../inputs/fs0436"},
  "0916": {"manifest": "../inputs/fw0916/Meta/main.mnf", "root": "../inputs/fs0916"},
  "0919": {"manifest": "../inputs/fw0919/Meta/main.mnf", "root": "../inputs/fs0919"}
}
```

```sh
# 系统提供 aarch64-linux-gnu-gcc 和配套 binutils 时
python3 -B maps/run.py --tag cross01 --inputs ../inputs.local.json --aarch64

# 或使用本地已解包的 Ubuntu GCC 9 AArch64 sysroot，另加 CPU 仿真
python3 -B maps/run.py --tag arm01 --inputs ../inputs.local.json --aarch64 \
  --toolroot ../toolchain/root --arm-replay python3
```

`--inputs` 可省略；省略后报告不含原包实测。交叉编译产物在 `build/maps/<tag>/<版本>/aarch64/`。

**两种 ARM64 验证各回答一个问题：**

1. `--arm-replay` 需要带 Unicorn 2 的 Python，WSL 也可指定已有 Windows Python 的路径。将参与链接每个库的同一批五个目标文件与纯内存测试宿主静态链接，比较模拟 CPU 的输出。
2. `--qemu` 通过 Linux 用户态 QEMU 和交叉工具链内的 ARM64 动态加载器，实际加载已链接的 **.so**。先查加载器选中的路径，再检验另外两版身份是否被拒绝，最后对比四段 TS 的每个字节及队列、恢复计数。使用的是工具链的 libc，不是车机系统。无需在操作系统注册 binfmt。

```sh
# 已有 aarch64-linux-gnu-gcc、配套运行库、QEMU、Unicorn 时
python3 -B maps/run.py --tag linux01 --aarch64 --arm-replay python3 \
  --qemu qemu-aarch64-static --arm-sysroot /usr/aarch64-linux-gnu
```

使用 `--toolroot` 时，默认查找该目录下的 `usr/aarch64-linux-gnu/lib/ld-linux-aarch64.so.1`。上述命令默认测本轮新编译的库；若还要直接测试 `maps/release/` 的文件，加 `--qemu-published`，要求它们与本轮构建逐字节相同，否则停止。编译器或编码器不同可能令二进制或样本摘要变化，不要为通过校验而改清单。报告中的 `aarch64_linux_so_emulated` 与 `target_linux_so_loaded` 分别表示模拟 Linux 和实际车机 Linux。

## 4. 宿主怎样接入

本版的 ELF 导出符号组为 `CNS3_MAPS_R76`。C 接口版本仍为 `MAPS_ABI = 1`。已有测试宿主需用本次同版库重新链接，不要只覆盖二进制文件。

入口是 [cns3_maps.h](include/cns3_maps.h)。各版均为 Linux AArch64、C ABI 1。宿主编译时使用 `-Imaps/include`；若使用 [帧环快照适配器](include/cns3_maps_ring.h)，再加 `-Isource`。只链接一个匹配目标的库。调用顺序：

1. 获取 `maps_display_request()` 的显示参数，交给宿主已有接口。宿主完成协商后把**真实返回**的流列表、avcC、同机身份、非零递增代次和限时租约填入 `maps_offer`。身份来自独立核对的文件记录，不是授权凭据。
2. 通过 `maps_create(&host)` 提供宿主的快照、确认、暂停、恢复、回读、节拍和队列回调。调用方保留完整、不可变的原始恢复记录。测试中的页面、驱动名称和设备编号均为虚构值，不能拿来当设备适配器。库没有默认硬件端点。
3. `maps_arm` 成功仅代表准备完成。单线程、非重入地调用 `maps_push`，每次输入一个完整 AVCC 访问单元，提供单调的 90 kHz 时间戳和真实 IDR 标记。更新通知走 `maps_check_config`。帧环使用稳定的同代次快照，先 `maps_ring_read` 再 `maps_ring_submit`；初次配置用来构造 offer。环本身不携带会话身份，不能仅凭槽号确定归属。
4. 宿主必须独立按时调用 `maps_poll`（建议间隔 ≤100 ms），不能只在来帧时检测失联。连续 2 秒无有效画面、页面失效、租约到期或写入错误时停止。驱动等待后提交前再查租约；归还视频缓冲时出现错误标志也不能算成功。库不会创建计时线程。输入要求渐进式 8-bit 4:2:0 H.264、单 SPS/PPS、顺序 I/P 分片；不支持 HEVC 或任意重排。直接接口单帧上限 2 MiB（含转换后的大小限制）；原有帧环另有每槽 256 KiB 上限。
5. `maps_teardown(m, generation, 111, connection)` 结束副屏，`maps_teardown(m, generation, 0, 0)` 结束整组。检查 `maps_read_status`：提交完成不等于肉眼可见；`CP_RECOVERY_REQUIRED` 不可宣称恢复，可在确认条件后用同代次 `maps_recover` 复核；`CP_CONFLICT` 不强行恢复。释放确认后再 `maps_destroy`。

返回值：`MAPS_OK` 正常，`MAPS_OTHER_STREAM` 留给原宿主，`MAPS_NEED_IDR` 等待关键帧，负数为拒绝或异常。完整的调用和反例见 [test_maps.c](tests/test_maps.c)。没有接入宿主时，单独复制库不会显示地图。

**移交时必须保留的边界**：`released` 仅指本方队列释放，不等于原始画面已恢复。必须另查 `output` 和 `last_error`。若停流、解除映射或关闭描述符发生异常，队列保留不确定状态，不能盲目重试关闭或把恢复失败当成功。没有原厂地图也必须有可核对的页面和原输出快照，退出按该快照还原，不要求启动导航引擎。

## 5. 本轮验证及限制

| 每个版本 | 输入 | 结果 |
|---|---:|---|
| 编号画面 | 90 帧 | 解码后 90/90 逐帧一致；4041 组提交和归还 |
| 仓库原有合成样本 | 60 帧 | 60/60 逐帧一致；2692 组提交和归还 |
| 断流，批量回放 | 删除编号样本第 14 帧，不插入独立心跳 | 1 次 IDR 请求，跳过 16 帧，从源第 31 帧恢复；73/73 期望画面一致 |
| 断流，持续计时 | 同一缺帧，89 次独立计时，模拟无地图但原视频有效 | 不重复视频帧；间隙保留 TS 时钟。73/73 画面与批量回放相同，时间线不同，回到原输出 |
| 版本交叉测试 | 3 版 × 其余 2 版 | 错包清单、错根目录、错库身份分别拒绝 |
| 接管与恢复 | 模拟页面、快照、队列 | 覆盖占用、未释放、页面丢失、所有权冲突、过期、退出与重入 |

基础回归 93 项（协调器 41、队列 25、视频 27），另有 44 项库接口和生命周期检查，重复回放不重复计数。主机常规与 ASan/UBSan 构建、ARM64 对象仿真、ARM64 Linux 动态库仿真的同场景输出逐字节一致。核对每帧解码像素 SHA-256、顺序、TS 同步字节、连续计数、PAT/PMT CRC、PCR/PTS、队列收支与模拟恢复。帧号按输入顺序从 1 开始计数，画面计数器从 000 开始。仿真用的编号图不是 Apple 地图原图。**真实手机协商、实际宿主回调、物理 AVB 设备与 320 仪表显示不在本轮测试内。**

## 6. 撤回与许可

在宿主构建中移除对应版本的 R76 依赖即可撤回集成。主机回放只写入本项目的 `build/` 目录，不会对车机执行任何操作。

本项目可许可的原创代码遵循 [MIT](../LICENSE)，原厂与第三方内容按各自许可处理，见 [第三方声明](../THIRD_PARTY_NOTICES.md)。参考包、固件、真实车辆日志、工具链和外部依赖不随本次补丁发布。
