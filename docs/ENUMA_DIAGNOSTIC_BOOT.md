# enuma Linux 6.18 临时启动诊断镜像

## ABL 适配候选（v1，尚未真机测试）

- 镜像：`D:\Tools\AndroidBuild\enuma-linux-6.18.32-abl-run-50480895658\boot-enuma-linux-6.18.32-diagnostic-abl-v1-candidate.img`
- 大小：81,018,880 字节；SHA-256：`72411a2c7c916f6e8066a992e6f44ffecb074ce1e0169de91e6e7335a9f6524d`
- 云构建：Actions run `50480895658`（fork 提交 `fb4619f`），产物 `sm8250-xiaomi-enuma-abl.dtb` SHA-256 `dd4d1bd160e7c6697c8a3f0455a413e074f714582fc44c165628dc5fadfcedc1`。
- 单一变量：kernel（SHA-256 `9f4d03fc…e23e88`）、ramdisk（SHA-256 `b46d7371…d897d91215`）、cmdline、OS version 与已测的 v0 候选逐字节一致；**只替换 appended DTB**（旧 `bb180c4f…f3679` → 新 `3db95515…b081e0e`）。
- 最终镜像内 DTB 已离线解析确认：`/memory`、`/chosen`、`/firmware/android`、`/mem-offline`、`/__symbols__`、`/soc`、`ramoops@b0000000`、`disp_rdump_region@b0400000`、`res_xbl_uefi_log_region@80880000`、`dfps_data_region@9e300000` 全部存在，`qcom,board-id=<0 0>`；ramoops 分区参数仍为 0xb0000000 / 4 MiB、console/pmsg 各 2 MiB。
- 重打包工具：`scripts/repack-enuma-diagnostic-with-abl.py`（从已测镜像提取 kernel/ramdisk/cmdline，仅替换 ABL DTB，并复用 `pack-enuma-diagnostic-boot.py` 的 ramoops 补丁与 v0 打包函数）。打包时发现两个易错点并已处理：boot v0 header 的 os_version 在偏移 44（不是偏移 16），Image 内有伪 FDT magic，必须按 FDT total-size 精确匹配尾部 DTB。
- 该镜像只做过离线构建与解析，**未执行 `fastboot boot`，未刷写任何分区**。再次真机测试须单独授权。

## 原 v0 候选（已临时启动过一次）

`boot-enuma-linux-6.18.32-diagnostic-v0-candidate.img`

构建来源：Linux 6.18.32-enuma Actions run `50000682818`。内核与 artifact Image 字节一致；基于本地原厂 recovery ramdisk，只加最小 USB ADB 触发 rc；未带入 elish 图形、相机、KeyMint、触摸或其他 HAL。候选实际 DTB 中 ramoops 为 `0xb0000000` / 4 MiB、console 2 MiB、pmsg 2 MiB、record/ecc 为 0。镜像为传统 boot header v0 + appended DTB。

- 大小：81,018,880 字节
- SHA-256：`131cf1b33a0d16e51a732a4c0bb9410b9558c0f2b6d6156dbb86010b602cc11f`
- 已按用户授权执行过一次 `fastboot boot`；Fastboot 返回 `Booting OKAY`，90 秒内无 ADB。随后 `fastboot reboot` 回到原 4.19 系统。未执行 `fastboot flash`，未写入持久分区。

## 日志收集

候选 `.config` 启用了 `CONFIG_PSTORE=y`、`CONFIG_PSTORE_CONSOLE=y`、`CONFIG_PSTORE_PMSG=y`、`CONFIG_PSTORE_RAM=y`；Actions 最终配置还启用了 `CONFIG_PSTORE_COMPRESS=y`。Linux 6.18.32 源码的 `ramoops_parse_dt()` 从 DT `reg` 读取区域，并分别解析 `record-size`、`console-size`、`pmsg-size`、`ecc-size`；`record-size=0` 只令 dmesg crash record 数量为 0，不关闭 console 或 pmsg。候选 `console-size=2 MiB`、`pmsg-size=2 MiB` 恰好占满 `reg` 的 4 MiB，属性组合符合该版本 ramoops 语义。下一次启动若 ADB 成功，优先立即保存：

```sh
adb shell 'dmesg > /tmp/dmesg.txt; cat /proc/cmdline > /tmp/cmdline.txt; ls -l /sys/fs/pstore; cat /sys/fs/pstore/console-ramoops-0 > /tmp/pstore-console.txt 2>/dev/null; cat /sys/fs/pstore/dmesg-ramoops-0 > /tmp/pstore-dmesg.txt 2>/dev/null'
adb pull /tmp/dmesg.txt
adb pull /tmp/cmdline.txt
adb pull /tmp/pstore-console.txt
adb pull /tmp/pstore-dmesg.txt
```

若系统起不来，恢复原系统后可从 `/sys/fs/pstore/` 读取残留记录；console 记录即使没有 panic 也可能保存 printk 输出，`dmesg-ramoops-N` crash record 则须触发相应 kmsg dump 且配置非零 record 区。ADB 流式日志需在主机侧启动 `adb logcat` / `adb shell dmesg -w` 并保持 USB 连接。诊断脚本不会自动启动测试内核、重启、发送串口数据或执行 Fastboot 命令。

### 串口采集与证据筛查脚本

脚本：`scripts/scan-enuma-boot-evidence.py`。日志扫描只读文件；串口模式以 8N1 打开指定 COM 口，只读接收原始字节，并另存 `.meta.json`（端口、波特率、时间、字节数和 SHA-256）。Windows 使用 Python 标准库 Win32 API；Linux/macOS 串口采集需 pyserial，离线扫描无额外依赖。

连接 UART 前须依据该板可靠的 pinout/维修资料确认 UART TX/RX/GND 和 I/O 电压，使用匹配电平的 USB-UART 适配器；不要猜测测试点或把 RS-232 电平直接接到 SoC。此脚本不控制复位，也不触发启动。先开始捕获，再由操作者按已批准的测试步骤启动镜像；用户尚未授权新一轮 `fastboot boot` 时，不要为了采集而启动候选。

Windows 主机示例（把 `COM7` 和日志路径替换为实值；默认 115200 baud、8N1、捕获 180 秒）：

```powershell
python .\\scripts\\scan-enuma-boot-evidence.py capture --port COM7 --baud 115200 --duration 180 --output .\\uart-enuma-boot.raw
python .\\scripts\\scan-enuma-boot-evidence.py scan .\\uart-enuma-boot.raw .\\dmesg.txt .\\pstore-console.bin --report .\\boot-evidence-report.json
```

若需持续捕获，设 `--duration 0`，按 Ctrl+C 正常结束并保留已捕获部分。也可直接把目录交给 `scan`；默认递归扫描常见日志扩展名，其他扩展名可用 `--all-files`。分类输出只表示“找到签名/未找到签名”，其中 6.18 版本 banner 是高置信度版本线索，`enuma618diag: post-fs reached` 只证明 init 走到该阶段，ramoops/pstore 注册只证明相关 backend 初始化线索；任何单条日志都必须结合采集时间、同一启动段及日志来源归属。Fastboot `Booting OKAY`、一般文本里的 `6.18` 和 pstore 文件名不计为内核启动证据。

## 已有 pstore 与 ramoops 离线核对（2026-12-17）

- 原机 live FDT：`tablet-running-live-fdt.dtb`，948,105 字节。其 `/reserved-memory` 下没有 ramoops 子节点，运行时 `/memory` 描述到 `0x80000000` 起始的 DRAM 区间。原 4.19 运行时 `/sys/module/ramoops/parameters/` 实测 `mem_address=0xb0000000`、`mem_size=4 MiB`、`console_size=2 MiB`、`pmsg_size=2 MiB`、`record_size=0`、`ecc=0`；原机 dmesg 曾记录 Qualcomm downstream `msm_reserve_ramoops_memory addr=b0000000,size=400000` 与后端注册成功。因此原机的 reservation/device 注册来自 downstream 平台路径，不是 runtime FDT 中的 upstream `reserved-memory/ramoops` 节点。
- Linux 6.18.32 目标源码 `fs/pstore/ram.c` 与 `drivers/of/of_reserved_mem.c`：可见 DT 中 `reg` 静态 reserved-memory 节点在早期扫描时通过 `memblock_mark_nomap()`/`memblock_reserve()` 处理；后续 ramoops platform driver 从该资源构造 zones 并 `pstore_register()`。这一路径不需要旧 Qualcomm 的 `ramoops_memreserve=4M` 参数。候选 DTB 的 `no-map` + `reg=<0 0xb0000000 0 0x400000>` 是上游声明内存的方式，但仅静态分析无法证明 ABL 交给该次启动的确实是此 DTB，也无法证明运行时保留和 probe 成功。
- upstream 6.18 `fs/pstore/ram_core.c` 的每个 persistent zone 头为 12 字节（u32 signature、atomic start、atomic size），其后才是数据区；启动时签名不匹配会清空该 zone。若 Qualcomm downstream 4.19 的 console zone 将 metadata/ECC/偏移放在不同位置或区大小不同，主机读取到交错 header/payload 是合理候选解释；目前缺 downstream 对应实现，尚不能验证此假设。`ecc=0` 说明不能用 ECC 解码纠错来恢复该原始记录。
- 两份 FDT 的地址差异：原运行树有 `disp_rdump_region`，node 名称标为 `@9c000000`，但 `reg` 实际指向 `0xb0400000`/16 MiB。候选源码仓库的完整 ABL 补丁脚本会按实际 reg 加 `disp_rdump_region@b0400000`，并补 `res_xbl_uefi_log_region@80880000` 与 `dfps_data_region@9e300000`；但实际 Fastboot 诊断打包器只调整 ramoops 属性，没有调用该完整 ABL 补丁。对实际启动候选 DTB 的解析也确认这三个节点均缺失，不能把脚本设计等同于候选已包含。原机 ramoops `0xb0000000–0xb0400000` 与 display dump `0xb0400000–0xb1400000` 相邻、不重叠；候选因缺 display dump 节点而未显式保留后者，ABL 或 Linux 是否另行保留未知。原运行树所列节点中没有与 ramoops 区间重叠的区域。候选 `/memory@80000000` 的 `reg` 为零长度，是预期 ABL 交接补丁之一，但尚未实机证明 ABL 填充/接受后 Linux 使用时无副作用。缺少这些设备/固件保留区是需要独立排除的启动风险，不能据此直接归因此次黑屏。
- pstore 原始 console 文件 `enuma-6.18.32-pstore-console-20261217.bin` 为 845,063 字节，SHA-256 `7675436e3fd6498c5eff4780607e4541298137fb7b93e85653ea9770e0db8f72`。exec-out 与 adb pull 两份独立副本字节数和哈希完全相同，排除主机导出方式改变内容。文件包含 4.19 启动和运行期的可辨识 printk 文本，但整体夹杂 23.6% 非正常控制字节（不含常见换行/制表）和 10.8% NUL；未发现统一的 UTF-16、固定宽度或简单位变换可恢复全文。Linux pstore console frontend 把 printk console 字节直接交给 backend；upstream 6.18 `persistent_ram_buffer` 头为 `sig`、`start`、`size`，后接 console payload，ramoops 读取时按环形 `start/size` 顺序拼接。正常 console 文本应可读，且 console 文件本身不要求 `====` crash header。现有字节异常更符合该物理区域被不同布局/头部解释、旧记录残留或数据遭破坏等可能性，不能确定具体机制；不应把混杂内容当成纯文本日志。
- 未在该记录中发现 `enuma618diag`、Linux 6.18 banner、panic 或 call trace；唯一 `6.18` 子串位于含 NUL/控制字节的混杂片段中，不构成 6.18 启动证据。故只能说“没有可靠识别到本次 6.18 日志”，不能据此断定 6.18 完全没有写过 ramoops。
- 运行树 bootargs 含 `mtdoops.mtddev=0`、`mtdoops.record_size=2097152` 等参数，但当前运行内核模块参数/dmesg 证明实际注册的是 ramoops backend；不要把这些启动参数与本次 pstore console 文件混为一谈。

## 严格限制

- 这是未经验证的诊断候选，不保证能启动，也不构成可刷包；只允许作为 `fastboot boot` 临时测试候选，禁止 `fastboot flash`。
- 传统 boot v0 + appended DTB 是为了避免先前 v2 header DTB 字段这一变量，并不能证明设备 ABL 接受此格式。
- 设备 fastboot 曾报告 `product: elish`；虽然用户已确认硬件为 enuma，且本候选命名按 enuma，实际 `fastboot boot` 前仍应再次确认设备序列号和产品信息。
- 诊断 ADB 仅在 Linux 启动推进到 Android init `post-fs` 且 USB configfs、FunctionFS、DWC3 gadget 可用后启动。若内核在此之前挂死，USB ADB 取不到日志；此时依靠 ramoops 或外接串口。
- 候选沿用原厂 vendor_boot cmdline，但其中没有 `ramoops_memreserve=4M`。这本身不应阻止主线 6.18 通过 DT `reserved-memory` 声明保留区；仍需真实启动日志核对 `Reserved memory`、`ramoops: using ...`、`Registered ramoops` 等。
- 原机 live FDT 与诊断候选 DTB 中 ramoops 地址一致，候选也有 `no-map`。不过原机 live FDT 没有 ramoops node，4.19 由 Qualcomm downstream 路径注册；这是两套实现，参数相同不等同于实现已验证兼容。
- pstore console 内容异常的根因未确定。当前候选/原机 ramoops 两个 2 MiB 子区的地址布局按 upstream 定义应为 console 在 0xb0000000 起、pmsg 紧随其后；若原机 downstream 对同一物理区使用不同偏移、额外 header/ECC 或反向排列，跨内核重用可能出现签名、size/start 不匹配。尚未取得原厂 4.19 downstream `ramoops` 切分代码，不能将此可能性写成已证实原因。
- 下一步应先从真实 6.18 启动日志确认交接 DTB 和 ramoops probe；若仍无法 USB ADB 取日志，优先采用外接串口/硬件调试输出，或取得原 4.19 downstream ramoops 源码核对内存切分与头部格式。再次 `fastboot boot` 需要用户重新明确授权；禁止 `fastboot flash`。
- 诊断候选已临时启动测试一次；下一次真机启动须先向用户说明变量、风险及恢复步骤，并等待明确授权。
