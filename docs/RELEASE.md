# 小米平板 5 Pro Wi-Fi · 澎湃 OS 4（Linux 6.18.32）v4 正式线刷包

仅适用于 **elish / K81A / M2105K81AC**，澎湃 OS 4（`OS4.0.6.0.XPYCNXM`），Linux `6.18.32`（发行档案：`elish-OS4.0.6.0.XPYCNXM-6.18.32-release-v4`）。不是卡刷包，请勿用于 5G 版或其他机型。

**不必选择屏幕或指纹厂商。** 两个 boot 只区分是否启用 Root，共用一个 `vendor_boot.img`。开机时根据 ABL 的面板 ID 自动匹配 CSOT / BOE 与对应触控固件，原厂指纹服务独立识别 FPC / Goodix。目前已在 CSOT + FPC 对照机上完成双启动镜像（`boot.img` / `boot_noroot.img`）验证；BOE 面板、Goodix 指纹、关机充电与完整持久升级流程仍建议在充分备份后实测。

本归档为 **v4 正式版线刷包**（基于 RC91 全量验收版定版），在 v3 基线上合入了全部实机根因修复与社区 PR #2 / PR #3（`@GustavMhaler`），已完成 `TODO.md` **14/22** 项验收（其余 8 项缺外设/独立安全专项/长稳项见下方及 [TODO.md](../TODO.md)）：
- **HyperOS `thermal_message` 只读温感兼容与零 `ENOENT` 刷屏（RC91，[0067](../patches/0067-thermal-elish-mi-thermal-message.patch)）**：仅在 `xiaomi,elish` 下注册 `/sys/devices/virtual/thermal/thermal_message`（`/sys/class/thermal/thermal_message`）只读属性 `board_sensor_temp`、`ambient_sensor_temp`、`temp_state`、`sconfig`，直接读取真实主线温区（优先 `skin_therm`、回退 `battery`，单位毫摄氏度，不伪造温度也不干预热保护）；实机消除 `ThermalResourceMonitor` 每 10 秒 `FileNotFoundException` 刷屏（`ENOENT` 归零），`dumpsys scenariorecognition` 机身温度恢复真实读数（`NORMAL`），`IThermal/default` 保持正常。
- **`elish618_touch_settings` 降权与开机零崩溃（RC91，`init.elish618.base.rc`）**：在 `sys.boot_completed=1` 授予 `/sys/bus/spi/devices/spi4.0/power/wakeup` 为 `system:system 0664`，将 `elish618_touch_settings` 改为 `user system` 经 `/system/bin/sh -c "exec /system/bin/app_process64 ..."` 启动；实机确认 `libzygisk.so` 零注入（`maps=NONE`）、双镜像冷启 **0 新 tombstone**，且切换 `double_tap_to_wake` 实时同步 `wakeup` 节点。
- **官方磁吸键盘（Pogo Pin）USB2 Host 与 MCU 上电（RC91，合入 PR #2 @GustavMhaler 并补齐 `vendor_boot` DTB 叠加）**：新增 `sm8250-xiaomi-elish-keyboard.dtsi` 启用 `usb_2` Host、`usb_2_hsphy` 供电与 `gpio155` 上拉，升级 `elish_pogo_kb_mon` 执行 `VDD(GPIO127) → 80 ms → RST(GPIO141) 30 ms` 上电复位时序，并在 `pack-display.mjs` 补齐 `vendor_boot.img` ABL DTB 叠加与节点断言（完整键盘枚举需配合新 `vendor_boot.img`；通用 HID 复合键鼠在原厂设置页的标签显示限制详见 PR #2）。
- **小米灵感触控笔（WGP）8 倍坐标与官方身份识别（RC91，合入 PR #3 @GustavMhaler）**：在 `nt36523_ts` 中将 WGP 笔坐标上限由 2 倍（`3199×5119`）修正为真实 8 倍（`12799×20479`，分辨率 86）并上报 `Vendor=0022 Product=4d80`（同时保留 v4 的压感上限、悬停距离与 `SW_PEN_INSERTED`），实机 `/proc/bus/input/devices` 与 `getevent -lp` 校验一致。
- **整晚卡 97% 充不满与温控保护（[0061](../patches/0061-power-elish-smb5-fv-jeita.patch)）**：在 `elish_chargepump_mon` 通过 PM8150B SPMI regmap 按原厂 `enuma_batterydata` 恢复非 FFC **4.45 V** 浮充上限（`0x1070=0x55`，严守 ≤4.45 V 不超压）、**4.40 V** 自动复充（`0x107e:0x107f=0x584e`）与完整软件/硬件 JEITA 温控（≤-10 ℃ / ≥58 ℃ 停充、48–58 ℃ 降压 4.10 V、`0x1090=0x1f` 硬件 JEITA 保持开启），并处理 `TERMINATE_CHARGE` 假截止卡死；实机已由 97% 平滑恒压充至 **100% Full**（4.441–4.444 V / 28.2–30.8 ℃）。
- **原装 67W 充电器一插即断连根治与满电 67W 图标对齐（[0062](../patches/0062-usb-typec-elish-67w-pd-stability.patch) + [0063](../patches/0063-usb-typec-ignore-pre-attach-hard-reset.patch) + [0064](../patches/0064-power-elish-report-verified-apdo-max.patch) + `pack-display.mjs`）**：
  - `0062` 将 `xiaomi,elish` 的 TCPM `sink-wait-cap-time-ms` 放宽至 `620 ms`、超时先发 `GET_SOURCE_CAP` 再决定是否 Hard Reset，在源端 PDO 未声明 `USB_COMM` 时于 `DR_SWAP` 期间屏蔽 `USB_ROLE_HOST`（既保留 67W Mi-PD UVDM 握手又彻底阻止误切 OTG Hub），并在拔线时清理陈旧 PDO 缓存；
  - `0063` 同步完整 `0056` PDPHY 修复并阻断未建连期（`!rx_enabled` / `!port->attached`）误收 `PMIC_PDPHY_SIG_RX_IRQ` Hard Reset 跳过 `SNK_ATTACHED` 触发 `ERROR_RECOVERY -> PORT_RESET` 的单次断连链路；
  - `0064` 在 `tcpm` 只读统计经小米认证（`port->attached && port->mi_verified`）的 `≤11 V` PPS APDO 最大功率（排除 20 V 笔记本档位），高电量涓流（`vbat > 4.38 V`）或温控区间不切换 PD 合同、不开启双电荷泵，仅只读上报原厂 `67W Max`（`quick_charge_type=4`、`power_max=67`、`apdo_max=67`），拔线或改插电脑 USB 自动清零；
  - **原装 67W 充电头实体机主实测通过**：RC86/RC87 全程零断连、零误切 OTG，`batterysecret` 认证解锁 `PDO 4: 3.6–11 V 6.1 A (67.1 W)`，100% 满电（4.442–4.444 V）下直出原厂 `67W Max`（`MiuiChargeManager mChargeSpeed=3`）且双电荷泵 `SC8551A` 严格保持 `online=0`、PD 合同维持固定 `9 V / 3 A`。（低于 90% 电量时的真实双电荷泵高功率直充曲线待低电量充电时补充实测。）
- **120 Hz 流畅度、`composer3` EBUSY 与冷解锁卡顿根治（RC83–RC85）**：在 `elish618_composer3` 提交前先无阻塞检测并排空上一帧 `prev_out_fence` 消除无效 `-EBUSY` ioctl 与 CRTC 锁竞争，并在 `present_fd < 0` 时防护 `ReleaseFences` 不向非空 AIDL 描述符写入 `-1`；按横屏线性 `ROT_90` RenderEngine 实测耗时将 `debug.sf.earlyGl.sf.duration` 调优至 `12.5 ms`，保持 AOSP/HyperOS 4 默认双滤波 `kawase2`（A/B 实测证实旧版 `kawase` 会在冷解锁 2560×2560 线性 `PassBlur` 上导致 `drm_sched-ring0` GPU 围栏卡死 5.7–7.6 s）；同时 `elish618_adb_guardian.sh` 跳过已是 `status=speed` 的系统包并移出无 DEX 的原生桌面，消除息屏后 `MiuiSystemUI` 23 s / 443 MB 重复 `dex2oat64` 风暴。对照机实测：冷解锁 137 ms 显屏、916 ms 桌面动画完成且零围栏超时，横屏桌面 8×160 ms 混合合成掉帧降至 **35/516（6.78%）**，设置 **0/438（0.00%，98.2% 稳 8 ms）**，抖音 **2/268（0.75%，全硬件平面）**，2400 帧仅 `ebusy=2`（0.083%），息屏 18 s 后 `dex2oat=0`。
- **侧边指纹供电/复位/唤醒对齐原厂（`src/qtee/fpc/`）**：按原厂 `fpc1540.ko` 补齐 `L4C 1.8 V` 高性能模式（`regulator-allow-set-load` / 100 mA）、上电时序内标准 `hw_reset` 脉冲及 `fpc_irq` 条件唤醒锁（移除错误清零 `fingerdown_wait`），保持 FPC/Goodix 自动识别与 `L4C 1.8 V` / `L10A 3.0 V` 电源互斥；机主实测全新 26 步录入全程零脏污/重复报错，且拔掉电脑供电（排除交流共模接地噪声影响电容式信噪比）后锁屏指纹解锁恢复正常，仅缺 Goodix 实物待补测。
- **蓝牙外设 HID 连接卡死与无输入根治（`elish618_bluetooth` + VINTF）**：补齐 HyperOS 4 `libbluetooth_jni.so` 在打开蓝牙 HID 设备时阻塞等待的 AIDL V1 `vendor.xiaomi.hw.touchfeature.ITouchFeature/default` 兼容接口；机主实测机械蓝牙键盘已可正常配对并输入文字（触控板手势与睡眠重连仍待带触控板实物复测）。
- **蓝牙耳机 A2DP 软件编码无声、视频卡顿与 15 秒强制断连根治（RC90，`elish618_bt_audio.sh` + `init.elish618.base.rc`）**：
  - 查明 `OS4.0.6.0.XPYCNXM` `/apex/com.android.bt/lib64/libbluetooth_jni.so` 中 `LHDCv2/v3/v5` 的软件编码函数均为纯 DSP offload 空桩（`send_frames` 直接 `ret`），软件 A2DP 模式下支持 LHDC 的耳机默认协商 `LHDCv5` 会导致 FMQ 8 KiB 队列写满并按 1000 ms 阻塞 `AudioFlinger`，造成耳机无声及抖音等视频播放时钟停滞；
  - 同步查明 `a2dp_encoding.cc::ack_stream_started` 的 HIDL 分支（`0x7f85c4`）遗漏了 `btif_av_cancel_start_suspend_timer()`（仅 AIDL 分支调用），导致播放满 15 秒必触发 `btif_av_start_suspend_timer_timeout` 强制断开 A2DP（`BTA_AvClose`）；
  - 在 `on load-bpf-programs`（`perform_apex_config` 完成 APEX 挂载之后、`zygote` 分叉 mount namespace 之前）通过 SHA-256 严格校验的 10 字节内存修补并 bind-mount `libbluetooth_jni.so`：跳过无软件编码器的 `LHDCv2/v3/v5`（仅保留真实软件编码器 `aptX/AAC/SBC`），并在 HIDL `ack_stream_started` 补齐 15 秒看门狗取消调用；
  - 对照机 RC90 双镜像实测：`Xiaomi 耳夹式耳机` 冷启自动直连 `AAC`（44.1 kHz / 16-bit 立体声），抖音持续播放 24 秒全程 **827/827 帧 / 3,387,392 字节 PCM** 零丢包、零下溢、零 `overflow`、零 15 秒断连，视频流畅渲染 3947 帧（卡顿 0.38%）。
- **Windows 11 高速 MTP 稳定修复（[0065](../patches/0065-usb-dwc3-elish-disable-usb2-gadget-lpm.patch) + [0066](../patches/0066-phy-qcom-snps-elish-usb2-hs-tuning.patch)）与 OTG / LSPosed 功能级验收**：
  - `0065` 对 `xiaomi,elish` 启用 `snps,usb2-gadget-lpm-disable`（`DCFG.LPMCap=0`、`bcdUSB=0x0200`），消除 `sm8250.dtsi` 关闭 PHY L1 休眠后仍向主机宣告 LPM 能力导致的 Windows xHCI L1 异常挂起；
  - `0066` 按原厂 `elish` DTBO（`fragment@142`）在 `phy-qcom-snps-femto-v2` 中仅对 `xiaomi,elish` 的 Type-C `usb2_phy0`（`0x088e3000`）恢复原厂 480 Mbps 眼图补偿序列（`0x6c=0x67`、`0x70=0x28`、`0x74=0x73`），补偿 FSA4480 开关与平板走线损耗；
  - **Windows 11 物理机（`10.0.26200 MTPClassDriver`）实测通过**：主板后置直出 USB 口下（部分机箱前置延长口 480 Mbps 衰减过大，建议优先使用主板直出或高品质数据线），默认 `max_speed=super-speed-plus` 与 `high-speed` 480 Mbps 均在 1 秒内 `CONFIGURED / On`，拔插不再弹出“无法识别的 USB 设备”，通知栏正常手动切换“传输文件”，双向/重复高速复制 APK（`666.apk`、`Magisk-v31.1.apk`）全程零 `Operation Canceled`；
  - macOS 原生 `IOKit/IOUSBLib` 实测 `mtp,adb` / 纯 `mtp` / `ptp,adb` 双向读写删除通过；实体 OTG U 盘（联想 `Thinkplus MU251` 31.5 GB FAT32）实测 Type-C 主机切换、`xhci` 枚举、`fsck_msdos`、`/storage/1B3D-111B` FUSE 挂载、媒体扫描与卸载恢复通过；Magisk 31.1 + `ZygiskNext v1.5.3` + `LSPosed v2.2.3 (7982)` 实现完整“已激活”（含 `HyperOS Runtime` `hyos_spawner`、`artd`、`installd` 注入），并通过 `IAmNotADeveloper 1.7.0` 与 `DisableFlagSecure 5.0.1` 跨重启真实注入验证。
- **已知边界与后续独立拆出项（8 项）**：BOE 面板与 Goodix 指纹模组实物复测、实体蓝牙触控板睡眠重连、手写笔侧边 IDT P9418 反向 5V 磁吸无线充守护（独立安全专项）、持久刷入后的关机充电与保数据全流程演练、低电量（<80%）67W 双电荷泵直充曲线及离电整晚长稳追踪。刷机前务必备份个人数据。

## 刷机前

- 确认 Bootloader 已解锁，备份个人文件和应用数据，准备好绑定的小米账号。刷入后不要重新锁定 Bootloader。
- 在电脑上安装 Android SDK Platform-Tools，确认能在终端运行 `adb`、`fastboot`。完整解压压缩包，保留所有文件的相对位置。
- 核对下载文件的 SHA-256。解压后可在包内执行 `shasum -a 256 -c SHA256SUMS.txt`，Linux 可用 `sha256sum -c SHA256SUMS.txt`。如有不一致，请停止刷入。
- 保数据升级时请从**原系统正常开机**，不要先临时引导或进入 Fastboot。用原密码解锁，开启 USB 调试并确认授权。只连接一台平板。在解压目录使用终端（Windows 使用 cmd）运行 `adb shell -T sh < check-upgrade.sh` 可单独只读检查，不会重启或刷写。该检查不能确认历史密钥来源或排除所有快照合并状态。
- 当前保数据入口不支持从已加密或加密状态不明的系统直接迁移。若因加密档案不符而停止，继续使用原系统并备份数据，不要修改系统属性、移除锁屏或尝试清空脚本。
- 若提示认证进程不稳定，请先正常重启原系统并完成首次解锁。若仍提示认证路径不符、无法读取状态或分区没有直接映射到 `super`，请停止操作。在原系统确认没有待重启的更新、没有正在合并的快照；不要手动取消合并、切槽或删除凭据来绕过检查。
- **仅清空安装**需要先关机，按住电源键和音量下键进入 Fastboot。保数据入口会自动检查原系统、按同一 USB 序列号重启进入 Fastboot 并继续刷写。两种入口都核对机型与解锁状态。保数据还要求 A 槽，不能为了通过检查手动切槽。

## 选择一个脚本

**保数据按兼容条件判断，不限定来源必须是 v3。** 旧版没有标记时，仅接受已知 OS4.0.6.0.XPYCNXM / 6.18.32-elish 基线；新版须匹配 `k81a-qti-f2fs-a1`，且来源代数不得高于目标。两条路径均核对原厂认证服务、用户解锁、虚拟 A/B、七个逻辑分区和数据挂载。相同档案可支持同代更新和后续升级；将来 v5 需用 v5 自己的包检查，不能拿 v4 包降级。软件凭据、无法解锁、来源不明或正在合并更新时请停止。`--from-v3` 只是 `--keep-data` 的旧别名，同样执行检查。检查不迁移密码或应用密钥。

| 用户数据 | Root | macOS / Linux | Windows |
| --- | --- | --- | --- |
| 保留 | Magisk | `./flash_all_except_storage.sh --keep-data` | `flash_all_except_storage.bat --keep-data` |
| 保留 | 无 | `./flash_all_except_storage_no_magisk.sh --keep-data` | `flash_all_except_storage_no_magisk.bat --keep-data` |
| **清空** | Magisk | `./flash_all.sh --erase-data` | `flash_all.bat --erase-data` |
| **清空** | 无 | `./flash_all_no_magisk.sh --erase-data` | `flash_all_no_magisk.bat --erase-data` |

在解压目录中运行所选命令，不传 `--panel`。不带确认参数时脚本会停止。MiFlash 不会自动传递这些参数，请使用命令行。**不要为解决保数据入口报错而改用清空命令**。不要在升级快照合并过程中操作。

两类入口都会固定 USB 序列号。需要指定设备时，在确认参数后追加一次 `-s 序列号`。保数据预检要求 ADB 正常退出且末行是 `ELISH_KEEP_DATA_CHECK_OK`，中断时不会重启。进入 Fastboot 后约 60 秒仍未找到同一设备会停止，尚未写入；此时检查驱动与线缆，长按电源键返回原系统，从解锁和预检重新开始。若已开始写入，不要按此方法强制重启。

脚本写入启动和系统分区并激活 A 槽。保留数据入口跳过 `userdata` 和 `metadata`，**清空入口会擦除全部用户数据、在电脑端生成 F2FS 并重写 metadata**。只有清空入口需要 `fastboot` 同目录的 `make_f2fs`（Windows 为 `make_f2fs.exe`）。不要仅擦除后启动，系统不会自动补做格式化。清空流程未在实机验收。刷写过程中不要拔线。出现错误时请保留终端输出，停止后续操作。

同源 v3 优先在电量充足、备份可用时用 `fastboot boot images/boot.img`（免 Root 选 `images/boot_noroot.img`）临时引导。重启即可退出临时内核，但不会撤销已安装的 Magisk 模块或应用状态，也不更新 `super` 和 `vendor_boot`，不能验收关机充电权限或完整升级。

**临时引导后黑屏或失联**：先短按一次电源键，记录时间和画面，再检查 `adb devices` 和 `fastboot devices`。仅 USB 失联不等于关机。若 ADB 在线，先采集下方诊断摘要；若已进入 Fastboot 且此前只做过临时引导、未写入任何分区，确认只连接该设备后用 `fastboot reboot` 返回原系统。若按键无响应且电脑无法识别，确认没有写入任务时再长按电源键重启。异常复位后可能进入 Fastboot，不能仅凭这个画面认定崩溃原因。恢复后避免连续重启，以免覆盖上一轮日志。

若已持久升级后出现黑屏或解锁循环，不要删除锁屏数据库、密钥库或恢复出厂设置；核实原版本与备份，使用原来匹配的启动镜像和系统分区恢复。B 槽没有完整系统，不能直接切换回退。

## 首次开机与使用限制

发生意外关机后，恢复开机并解锁，尽量在再次重启之前从包内终端运行 `adb shell -T sh < diagnose-shutdown.sh`（Windows 使用 cmd）。脚本只读，筛选上次控制台、关机和重启摘要，不导出完整日志。没有记录不代表没有异常；如有临界电量提示，先保证安全，不要反复开机复现。

如果是解锁后桌面消失又重新出现，请在**重启前**运行同一命令。`current_home` 只列当前日志中能确认属于桌面的进程和组件事件；`missing_widget_id` 表示尚未取得组件 ID，不能单独证明退出原因。`current_control` 和 `current_last_wake` 仅描述本次启动，不能用当前中断编号推断上一次失联的原因。

若出现开机动画后回到锁屏，`current_sf_abort` 会筛选 SurfaceFlinger 的纹理创建失败时间、尺寸和格式。请说明当时正在解锁、移动指针还是播放视频；格式本身不能确定是哪个应用引起。完整重启可能清除这部分记录。

- 首次启动可能需要用绑定的小米账号激活。请设置并记住锁屏密码。使用 USB 调试时，首次连接需在平板上确认授权。
- 带 Root 版本可安装随包提供的 Magisk 31.1 管理器。无 Root 版本仍使用 magiskinit 引导，不启用 Magisk 的 Root 服务。
- 本移植系统关闭了 AVB 校验，SELinux 处于 Permissive 模式，用户数据未启用文件级加密。请勿将本机用于存放敏感数据。
- 指纹使用原厂认证服务。人脸解锁采用 2D 软件比对，未接入 TEE，不能用于支付认证。相关开源许可见 `FACE-LICENSES.txt`。
- 启动画面切换可能短暂黑屏。原生分辨率支持 120 Hz，部分应用开关动画仍会掉帧。低电量关机充电和长时间待机后的唤醒尚未完整验证。
- RC70–RC85 启用 SM8250 DPU 多平面硬件叠加与混合合成、`SCHED_FIFO`/大核绑核、`page-cluster=0`/`lru_gen/min_ttl_ms=1000`，补齐提交前 `prev_out_fence` 预排空、`present_fd < 0` `ReleaseFences` 防护、`earlyGl=12.5 ms` 与 `kawase2` 双滤波模糊，并消除息屏后 `MiuiSystemUI` 重复 `dex2oat64` 占用。RC85 对照机实测：冷解锁 137 ms 显屏、零 GPU 围栏超时，设置 6×160 ms 快滑掉帧 0/438（0.00%，98.2% 稳在 8 ms，`averageFrameDuration` 0.053 ms），抖音快滑切视频 2/268（0.75%，全硬件平面），横屏桌面 8×160 ms 混合合成掉帧降至 35/516（6.78%，`averageRenderEngineTiming` 4.578 ms），2400 帧仅 `ebusy=2`（0.083%）；红果首次冷启后台 GC 期立即切设置仍可能出现偶发长帧，开机动画仍可能短暂定帧。仅临时引导时，正常重启即可退出这项调度调整。
- 无线网络：RC72–RC80 修复原厂 `wpa_supplicant` `COUNTRY XX` 私有 ioctl、关闭 `ath11k` 802.11d 劫持、解除默认 `US` 交集与恢复期默认国家码覆盖（0055、0058），并在 RC80 启用 QCA6390 `s2idle` 真 WoW 挂起/恢复（0059）。实测多轮真实 `s2idle` 息屏全程零断连（`carrier_down_count` 不增）、唤醒后 0% 丢包，中国区完整开放 2.4G CH1–13 与 5G CH36–64 / 149–165。异常丢链兜底补扫仍保留。
- 视频：修正 YV12 行距、NV12/YV12 渲染能力上报及系统等待不存在的 AIDL Widevine 服务的问题，仍使用原厂 HIDL 插件。实测红果短剧连续 16 次切集/回看、抖音连续换片与 24 秒播放全部动态出画、44.1 kHz 立体声音轨正常、0 次 EGL 12300 与 0 崩溃，扫码登录及冷启动保留登录态已核验。NV12 请求 GPU 写入与 NV21 GPU 导入仍按硬件限制拒绝。
- 音频：机主确认外放清晰。主声卡由系统先混音再送出，已核对视频和第二条音轨并发时的播放节奏；RC90 已在软件 A2DP 路径屏蔽无软件编码器的 `LHDCv2/v3/v5` 空桩并补齐 HIDL 15 秒定时器取消，实测蓝牙耳机直连 AAC 持续播放 24 秒零断连零丢包并经机主实听确认正常。有线耳机插拔、充电器插拔和其他硬件批次仍需复测。
- USB：RC71–RC73 修复 ConfigFS `UDC="none"` 解绑，实测 `adb ↔ mtp,adb ↔ 纯 mtp ↔ adb` 往返切模零 `UDC busy`，纯 MTP（`0x2717:0xff40`）与 `mtp,adb`（`0x2717:0xff48`）均具备 `MS OS 1.0 CompatID=MTP`；RC88–RC89 合入 `0065` 关闭 USB2 Gadget LPM 及 `0066` 恢复原厂 Type-C HS-PHY 眼图调优，已在 Windows 11 物理机主板直出口完成 480 Mbps 高速 MTP 热插拔、通知栏切模与重复大文件复制验收，并在实机完成 OTG FAT32 U 盘挂载、扫描与拔出恢复验收；RC91 合入 PR #2 / PR #3 启用第二路 `usb_2` Host（Pogo 磁吸键盘，需刷入新版 `vendor_boot.img`）与 WGP 手写笔 8 倍坐标/`0022:4d80` 识别。注：macOS 无内置 MTP 驱动，未开启 OpenMTP / Android File Transfer 发起 `GetDeviceInfo` 握手满 10 秒时平板会弹出“电脑暂时无法使用传输文件”提示，属系统正常超时提醒；Windows 端如遇机箱前置面板延长口信号衰减，请改插主板后置直出 USB 口或更换短线。低电量 67W 直充曲线、蓝牙触控板与本机实测 Pogo/手写笔实物仍需复测。无线频规库许可见 `WIRELESS-REGDB-LICENSE.txt`。
- 指针：RC43 修复触控板显示 BGRA 指针时引发的系统软重启。已用虚拟设备在系统界面验证滚动与点击；实体蓝牙配对及睡眠重连尚未验收。
- 办公：RC53 起，主用户解锁且 MSLg 服务运行时，对下载和文档目录顶层写入或移入的 DWG、DXF、DOC(X)、XLS(X)、PPT(X) 请求 Android 更新单文件索引。已验证触控编辑 DWG 后按新索引重开。子目录、其他用户、Windows 端刷新及原生 CAJ 尚未验收。
- 内存：RC54 在 elish 启用 zram0 时尝试提前准备至多 12 MiB 交换表，减少内存回收期间的临时分配。仍需复测首次解锁后的多应用启动和长时间使用。只做临时引导时，正常重启可退出这两项调整，不会撤销已经保存的文档或索引更新。
- 反馈请附版本、时间和复现步骤，勿上传登录二维码、验证码、账号、密钥或未经处理的完整日志。
- 遇到异常关机，恢复开机后尽快在含 `diagnose-shutdown.sh` 的目录（源码在 `scripts/`）用终端运行 `adb shell -T sh < diagnose-shutdown.sh`，Windows 用 cmd。仅需已授权的 USB 调试，不需 root。提供事发时间附近的摘要，以及是否手动重启、是否插线。`last_sample` 只列最后一次有更新的字段，不是关机瞬间测量；日志缺失不代表没有故障。
