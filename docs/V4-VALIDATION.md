# elish v4 验证记录

[总项清单](../TODO.md) · 基线：v3 / `ee649fa` · [GitHub Issue #1](https://github.com/Lw5959/xiaomi-elish-linux-6.18/issues/1)

01–18 来自其他用户和远端 issue；19–20 为外设需求；21 是机主在本机补充的反馈。对照机为 elish / CSOT / FPC，运行 OS4.0.6.0.XPYCNXM、6.18.32-elish，连接 macOS USB，未接原厂快充头。下文区分对照机观测和外部复现。

## 当前进度 · 2026-12-20 16:18 北京时间

**07 `release-v4.7z` 完整解压与实机持久 `--keep-data` 保数据线刷验收通过（TODO 推进至 15/22，剩余 7 项独立拆出）。**
- **实机完整刷机流程验收（`e7b9a941`）**：完整解压 `dist/elish-OS4.0.6.0.XPYCNXM-6.18.32-release-v4.7z`（SHA-256 `d3108317cc83e279095c217b41d4389d4de89a7f4390fe0f7f477a6d8282069f`），在解压目录内执行 `shasum -a 256 -c SHA256SUMS.txt` 22 项全 `OK`，随后执行 `./flash_all_except_storage.sh --keep-data -s e7b9a941`：通过只读预检（`ELISH_KEEP_DATA_CHECK_OK`）→ 自动重启进 Fastboot → 依次刷入 `vbmeta_a/b`、`vbmeta_system_a/b`、`dtbo_a`、`vendor_boot_a`、`boot_a` 与 13 分片 `super.img`（216.7 s）→ 激活 A 槽并冷启（总耗时 4 分 37 秒，退出码 `0`）。
- **新版 `vendor_boot.img` DTB 实机生效确认**：
  - PR #2 Pogo 磁吸键盘第二路 USB2 Host 已自动拉起：`/sys/bus/platform/devices/88e4000.phy`、`a8f8800.usb`、`a800000.usb/xhci-hcd.4.auto` 全部绑定，**`1-1: 3206:3ffc Pad`**（Nanosic WN8031F 键盘 MCU）首启免手动自动枚举成功，`/sys/devices/platform/xiaomi-keyboard/{attached=1,irq_count=8}`；
  - 板载三路热敏电阻 IIO 通道全部在线：`skin_therm=33.4℃`、`pa_therm1=32.0℃`、`skin_msm_therm=30.9℃`。
- **保数据与凭据保留最终验收（勾选第 07 项）**：机主以原锁屏密码一次正常解锁，`sys.user.0.ce_available=true`，用户目录、已装应用、Magisk 31.1 + LSPosed 全部保留无损，再次运行 `check-upgrade.sh` 返回 `ELISH_KEEP_DATA_CHECK_OK`，`0` 新 tombstone，`THERMAL_RES_ENOENT=0`，`TOUCH_ZYGISK_MAPS=NONE`。

## 2026-12-20 15:48 北京时间

**05、06、10、18、21 RC91 底层两项打磨 + 社区 PR #2/#3 合入与 `vendor_boot` DTB 补齐、双镜像全量复验及唯一统一 `.7z` 交付（TODO 更新至 14/22，剩余 8 项已按“缺外设/独立专项”与“需持久刷机/长稳离电”独立拆出）。**
- **RC91 底层两项打磨（对照机实测 100% 通过）**：
  1. **HyperOS `thermal_message` 只读温感兼容（[0067-thermal-elish-mi-thermal-message.patch](../patches/0067-thermal-elish-mi-thermal-message.patch)）**：在 `drivers/thermal/thermal_core.c` 仅对 `xiaomi,elish` 注册 `/sys/devices/virtual/thermal/thermal_message`（`/sys/class/thermal/thermal_message`，继承 `u:object_r:sysfs_thermal:s0`），提供 `board_sensor_temp`（优先读 `skin_therm`、回退真实 `battery` 温区，单位 m°C）、`ambient_sensor_temp`、`temp_state`（`0`）、`sconfig`（`-1`），绝不伪造温度或改动热保护 trip。实机 `board_sensor_temp=30500` 与 `battery_tz=30500` 一致，`dumpsys scenariorecognition` `[Temperature]` 由 `0` 恢复为真实 `LastTemperature: 30400` / `Value: 29 NORMAL`，`ThermalResourceMonitor` 每 10 秒 `FileNotFoundException` 刷屏从 4,026 条/30 分钟彻底清零（`THERMAL_RES_ENOENT=0`），`android.hardware.thermal.IThermal/default` 在线。
  2. **`elish618_touch_settings` 降权与开机零崩溃（[init.elish618.base.rc](../scripts/ramdisk/init.elish618.base.rc)）**：定位 RC90 每次开机必现的 `tombstone_20..23`（`SIGSEGV` 于 `ZygiskNext` `libzygisk.so`）根因是 `init` 以 `user root` 直接拉起 `/system/bin/app_process` 触发误注入；改为在 `sys.boot_completed=1` 授权 `/sys/bus/spi/devices/spi4.0/power/wakeup` 为 `system:system 0664`，并将服务改为 `user system` 经 `/system/bin/sh -c "exec /system/bin/app_process64 ..."` 启动。对照机实测 `/proc/$PID/maps` 中 `libzygisk.so` 彻底清零（`NONE`），连续双变体冷启 **0 新 tombstone**，实时切换 `double_tap_to_wake` `1 → 0 → 1` 同步 `spi4.0/power/wakeup`（`enabled → disabled → enabled`）通过。
- **社区 PR #2 与 PR #3 合入及打包链补齐（致谢 `@GustavMhaler`）**：
  1. **PR #2（Pogo 磁吸键盘 USB2 Host 与 MCU 上电）**：合入 [sm8250-xiaomi-elish-keyboard.dtsi](../src/kernel/arch/arm64/boot/dts/qcom/sm8250-xiaomi-elish-keyboard.dtsi)、`sm8250-xiaomi-elish-{boe,csot}.dts` 引用与 [elish_pogo_kb_mon.c](../src/kernel/drivers/input/keyboard/elish_pogo_kb_mon.c)（`VDD(GPIO127) → 80 ms → RST(GPIO141) 30 ms` 上电复位时序），并在审阅中补齐 [pack-display.mjs](../scripts/pack-display.mjs) 的 `boardDtsi` 列表（新增 `"keyboard"` 与 `usb_2` / `usb_2_dwc3` / `usb_2_hsphy` / `keyboard-mcu-default-state` ABL DTB 叠加断言），确保 `vendor_boot.img` 真正携带第二路 USB2 Host 配置；同时核对 `elish618_otg.sh`、`elish618_early.sh` OTG `fstab`、`0065`/`0066` 均严格限定 `usb_1 (a600000.dwc3 / 0x088e3000)`，与 `usb_2` 零冲突。对照机实测 `/sys/devices/platform/xiaomi-keyboard/{attached=0,irq_count=5}` 上电探测正常（完整 USB2 键鼠枚举需刷入含新 DTB 的 `vendor_boot.img`）。
  2. **PR #3（WGP 主动笔 8 倍坐标与小米灵感触控笔身份识别）**：合入 [nt36xxx.c](../src/kernel/drivers/input/touchscreen/nt36523/nt36xxx.c)（保留本地 v4 压感钳位 `4095`、`distance` 布尔判断与 `SW_PEN_INSERTED`），将 `ABS_X`/`ABS_Y` 修正为 `0..12799` × `0..20479`（分辨率 `86`）并上报 `Vendor=0022 Product=4d80`。对照机实测 `/proc/bus/input/devices` 显示 `I: Bus=001c Vendor=0022 Product=4d80 Version=0000` / `N: Name="NVTCapacitivePen"`，`getevent -lp /dev/input/event4` 实读 `ABS_X max 12799 res 86`、`ABS_Y max 20479 res 86`、`ABS_PRESSURE max 4095`、`SW_PEN_INSERTED` 全部一致。注：手写笔侧边磁吸反向 5V 无线充守护（IDT P9418 TX / FOD / 温控 / 离位断电）不在 PR #3 内，因缺实体笔与安全红线，已独立拆出后续专项处理。
- **验收清单更新（14/22 已过 + 8 项独立拆出）**：机主确认蓝牙耳机听感与抖音播放完全正常、并确认第 `18`（双击亮屏/蓝牙音频/OTG/WPS/CAJ/中望 CAD 实际使用）、`21`（抖音扫码登录态）、`05`（67W 认证/图标/温控，低电 <80% 双电荷泵曲线待日常补测）、`06`（插电持续音画不卡顿）、`10`（WCD938x 误走耳机修复/外放/蓝牙无声根治，实体 Type-C 有线耳机插拔待有线材时补测）已按约定核验勾选；其余 8 项（`12` Goodix 实物、`17` BOE 实物、`19` 实体蓝牙触控板睡眠重连与 Pogo HID 拆分、`20` P9418 磁吸无线充与实体笔、`04` 持久刷入关机充电、`07` 授权后持久保数据演练、`01`/`02` 多日离电整晚待机与低电放电跟踪）已在 [TODO.md](../TODO.md) 明确拆出。
- **RC91 最终双镜像真机验收与唯一统一 `.7z` 交付（2026-12-20 15:33–15:47 北京时间）**：
  - **`build/v4/rc91/images/boot_noroot.img`**（SHA-256 `5a46755155ac8e6a2a71290887e277200977c7d576e6074981337ac789c04f68`）：`fastboot -s e7b9a941 boot` 冷启验收通过，`noroot_magiskd=none`、`/debug_ramdisk/{su,magisk}` 不存在、`NVTCapacitivePen` 在线、`board_sensor_temp=30200`、`scenariorecognition LastTemperature=30200 (NORMAL)`、`THERMAL_RES_ENOENT=0`、`elish618_touch_settings` (`uid=1000`) 双击唤醒切换 `enabled → disabled → enabled` 通过、`libbluetooth_jni.so` 补丁 `0a359b62…` 生效、4 签名模块全加载、5200 MHz Wi-Fi 在线、电池 `100% Full / 4.444 V`、静音 `sys:38 glb:0`。
  - **`build/v4/rc91/images/boot.img`**（SHA-256 `916b37c82f3d9d3c174e024bdbd4ac745db8edcfa4e40183cfd54d5436a2db2f`）：`fastboot -s e7b9a941 boot` 冷启验收通过并留机待命，`magiskd` + `lspd` 在线、`xiaomi-keyboard (attached=0, irq_count=5)`、`NVTCapacitivePen (0022:4d80, 12799×20479 res 86)`、`board_sensor_temp=30500`、`scenariorecognition LastTemperature=30400 (NORMAL)`、`THERMAL_RES_ENOENT=0`、`elish618_touch_settings` (`uid=1000`, `TOUCH_ZYGISK_MAPS=NONE`, 0 新 tombstone，双击唤醒切换通过)、`BT_JNI_SHA=0a359b62…`、`blur=kawase2`、`earlyGl.sf=12500000`、`IThermal/default` & `ITouchFeature/default` 在线、`DCFG=0x00a00808`、5200 MHz Wi-Fi、电池 `100% Full / 4.444 V`、静音 `sys:38 glb:0`，已息屏。
  - **`build/v4/rc91/images/vendor_boot.img`**：SHA-256 `f27ce95fb15a0b9b2facb49779d79ebb91082f2d8dc5655cc75d971bc59506f5`（含 `keyboard.dtsi` 叠加断言与 `--check-boot` 全通过）。
  - **最终正式归档（基于 RC91 定版）**：`dist/elish-OS4.0.6.0.XPYCNXM-6.18.32-release-v4.7z`（8,138,218,893 字节 / 7,761 MiB，包内顶层目录 `elish-OS4.0.6.0.XPYCNXM-6.18.32-release-v4`，SHA-256 `d3108317cc83e279095c217b41d4389d4de89a7f4390fe0f7f477a6d8282069f`，由 `package-v4.go --release` 生成；同名 `.7z.sha256`、`7z t`、全部 22 份 `SHA256SUMS.txt` 流式哈希、`README.md` 与 `docs/RELEASE.md` 逐字节比对、6 份 `.sh` 语法与 4 份 `.bat` CRLF 校验全部 `OK`）。已将过渡的 `rc90` / `rc91-test` 归档移入废纸篓，`dist/` 仅保留 `release-v3.7z` 与最新 `release-v4.7z`。

## 2026-12-20 14:48 北京时间

**12、17、18 RC90 蓝牙耳机 A2DP 无声/抖音卡顿与 15 秒断连双根因彻底修复、指纹拔线实测确认及双镜像唯一 `.7z` 交付（TODO 9/22 维持不变，第 12 项仅缺 Goodix 实物、第 18 项待机主佩戴耳机听感及长充实体双击复测）。**
- **18（蓝牙耳机 A2DP 软件编码无声、抖音视频停滞与 15 秒强制断连双根因定位与 RC90 根治）**：
  1. **根因一（LHDCv2/v3/v5 软件编码空桩导致 FMQ 写满死锁）**：真机捕获 `Xiaomi 耳夹式耳机`（`00:13:D6:8B:AA:29`）在 RC89 软件 A2DP 路径下默认协商 `LHDCv5`（`codec=19`，`48 kHz / 24-bit`），`BTAudioProviderSession` 持续打印 `data 0/2880 overflow 1000 ms`，`AudioFlinger::out_write` 每次阻塞 1000 ms 导致抖音音视频时钟冻结且耳机无声。对 `OS4.0.6.0.XPYCNXM` `/apex/com.android.bt/lib64/libbluetooth_jni.so` 反汇编实证：`a2dp_vendor_lhdcv5_encoder.cc`、`lhdcv3_encoder.cc`、`lhdcv2_encoder.cc` 的 `send_frames` 均为纯 DSP offload 空桩（直接 `bti c; ret`，从未读取 FMQ），而 `Bluetooth.apk`（`A2dpCodecConfig`）在 `mA2dpOffloadEnabled=false` 时仍未禁用 LHDC（仅跳过了 `aptX HD`/`LDAC`/`aptX Adaptive`，且 `MIHC` 由 native 默认禁用）；`aptX`、`AAC`、`SBC`、`Opus` 均具备完整静态链接软件编码器。
  2. **根因二（HyperOS 4 HIDL 路径 `ack_stream_started` 遗漏取消 15 秒看门狗）**：实机连续播放验收中抓到播放满 15.0 s 时触发 `btif_av_start_suspend_timer_timeout` 并执行 `btif_av_source_disconnect` / `BTA_AvClose` 强制断开耳机。反汇编 `a2dp_encoding.cc::ack_stream_started` 实证：小米仅在 `GetHalTransport() == 2 (AIDL)` 分支（`0x7f85d8`）调用了 `btif_av_cancel_start_suspend_timer()`，而在 `GetHalTransport() == 1 (HIDL)` 分支（`0x7f85bc..0x7f85c4`）遗漏了该调用。
  3. **修复实现**：在 [elish618_bt_audio.sh](../scripts/ramdisk/elish618_bt_audio.sh) 新增 `--disable-offload-stubs` 模式并由 [init.elish618.base.rc](../scripts/ramdisk/init.elish618.base.rc) 在 `on load-bpf-programs`（`perform_apex_config` 挂载 APEX 之后、`zygote` 分叉 mount namespace 之前）执行，对 `libbluetooth_jni.so`（严格校验原 SHA-256 `7155b386a180f59bc77430e2f7aa405430d233a9a4487ac036dd0183da3fa1ad` → 修补后 `0a359b62b354c8b6bfeb3de76379e2a0fa4d7eaa76b319828dd153383f85096b`）实施 10 字节内存修补并 bind-mount 至 `/apex/com.android.bt*/lib64/libbluetooth_jni.so`：① 将 `A2dpCodecs::init` 跳转表（`0x14c8ba`）索引 `12/13/19`（`LHDC_V2/V3/V5`）置 `0x0000`（与已跳过的 `LHDC_V1` 一致）；② 将 `0x7f85c4` 处 `b 0x7f8654` 改为 `bl 0x6ba054`（`btif_av_cancel_start_suspend_timer()`）。
  4. **RC90 真机冷启 24 秒持续抖音播放验收**：冷启后 `com.android.bluetooth` 直接映射修补后的 tmpfs inode（`00:29:66`，SHA-256 `0a359b62…`），`A2dpCodecs::init` 仅初始化 `AptX / AAC / SBC`；无任何白名单属性下 `Xiaomi 耳夹式耳机` 自动直连 `AAC`（44.1 kHz / 16-bit 立体声）；抖音持续播放 **24 秒**（跨过原 15 s 断连点）：`ack_stream_started` 68 ms 后即触发 `btif_av_cancel_start_suspend_timer`，全程 **827/827 帧 / `3,387,392 / 3,387,392` 字节 PCM** 编码零丢包、零下溢、零 `overflow 1000 ms`、零超时断连，抖音流畅渲染 **3947 帧**（卡顿率 `0.38%`）。（耳机实际听感待机主佩戴确认。）
- **12（侧边 FPC1540 拔电解锁实测确认）**：机主实测拔掉 MacBook Pro USB-C 供电后锁屏指纹解锁恢复正常，证实此前插线连续按压 `quality=27–50` 确系交流共模接地噪声干扰电容传感信噪比，而非内核驱动或供电回归；本项仅因缺少 Goodix 实物硬件保留未勾。
- **RC90 双镜像真机验收与唯一统一 `.7z` 交付（2026-12-20 14:33–14:47 北京时间）**：
  - **`build/v4/rc90/images/boot.img`**（SHA-256 `02f94691721d7652cd40cf3b31891f47607126cfb326e9ce4c365709d7188289`）：临时引导冷启（32 s）完成上述 24 s 抖音蓝牙 AAC 播放验收，并在免 Root 复核后恢复留机待命（`magiskd=1373`、`lspd=4`、`0a359b62…` 补丁生效、`Xiaomi 耳夹式耳机` 在线 AAC、静音 `sys_ringer=38 (0x26)` / `global_ringer=0` / `vol_spk=1`、电池 `100% Full / 4.411 V`、`check-upgrade.sh` 返回 `ELISH_KEEP_DATA_CHECK_OK`，已安全息屏）。
  - **`build/v4/rc90/images/boot_noroot.img`**（SHA-256 `723277ec601519ff9e39f4bc2cb6c7352aac68621bcc1d42bc8b1bfc80dac0db`）：临时引导冷启（33 s）验收通过：`noroot_magiskd=none`、`/debug_ramdisk/{su,magisk}` 不存在、`libbluetooth_jni.so` 已生效（`0a359b62…`）、`Xiaomi 耳夹式耳机` 自动直连 `AAC`（`mCodecsLocalCapabilities=[AptX, AAC, SBC]`）、`blur=kawase2`、`earlyGl=12500000`、`ITouchFeature/default` 在线、4 个签名模块全加载、5200 MHz Wi-Fi 6 在线、电池 `100% Full / 4.409 V`、静音 `0x26 / vol=1/150`、`check-upgrade.sh` 返回 `ELISH_KEEP_DATA_CHECK_OK`。
  - **`build/v4/rc90/images/vendor_boot.img`**：SHA-256 `dd89776b1aba21246b8f614a65d2dd6303a88eb795955095a4c7dde166e8b5c1`（`--check-boot` 通过）。
  - **最终候选归档**：`dist/elish-OS4.0.6.0.XPYCNXM-6.18.32-v4-rc90-test.7z`（8,140,011,017 字节 / 7,763 MiB，SHA-256 `4aa8da3c318f30417bd73b939bfbb7ee81c612a3619781569544b02c40bee42e`，同名 `.7z.sha256`、`7z t`、全部 22 份 `SHA256SUMS.txt` 流式校验、`README.md` 与 `docs/RELEASE.md` 逐字节比对、`.sh` 语法与 `.bat` CRLF 全部 `OK`）。已将旧 `rc89` 归档与构建目录移入废纸篓，`dist/` 仅保留 `v3.7z` 基线与最新 `v4-rc90-test.7z`。

## 2026-12-20 13:48 北京时间

**03、05、12、14、17、18 RC86–RC89 原装 67W 实机零断连与满电 `67W Max` 图标验收、实体 OTG U 盘验收、Windows 11 480 Mbps 高速 MTP 根治与双镜像统一 `.7z` 交付（TODO 9/22，新增勾选第 03、14 项）。**
- **03、05（原装 67W 实体充电头实机零断连与满电 `67W Max` 图标对齐通过，勾选第 03 项；低电量 PPS 高功率直充曲线待复测，第 05 项保留未勾）**：
  1. [0063-usb-typec-ignore-pre-attach-hard-reset.patch](../patches/0063-usb-typec-ignore-pre-attach-hard-reset.patch) 在 `qcom_pmic_typec_pdphy.c` 与 `tcpm.c` 补齐完整 `0056` 修复并忽略未建连期（`!rx_enabled` / `!port->attached`）的 `PMIC_PDPHY_SIG_RX_IRQ` Hard Reset 误触发，根治插入原装 67W 头时跳过 `SNK_ATTACHED` 触发 `ERROR_RECOVERY -> PORT_RESET` 的单次闪断。
  2. [0064-power-elish-report-verified-apdo-max.patch](../patches/0064-power-elish-report-verified-apdo-max.patch) 按方案 B 对齐原厂满电图标：在 `tcpm` 只读统计经小米认证（`port->attached && port->mi_verified`）的 `≤11 V` PPS APDO 最大功率（过滤 20 V 笔记本档位），当 `vbat > 4.38 V` 或处于温控保护区间时严守安全红线（不切换 PD 合同、不开启双电荷泵），仅只读上报原厂 `quick_charge_type=4`、`power_max=67`、`apdo_max=67`、`pd_verifed=1`、`real_type=USB_PD`，拔线或改插电脑 USB 时清零。
  3. **RC87 原装 67W 充电头无线 ADB（`192.168.10.161:5555`）实机实测**：`98.143 s` 插入 → `98.404 s` Mi-PD VID `0x2717/0x7561` → `99.651 s` `batterysecret: success to verify pd digest` → `99.971 s` `GET_SOURCE_CAP` → `99.976 s`（+5 ms）上报 `qc_type=4 power=67W apdo=67W real=USB_PD`，持续 88 s 至 `186.367 s` 手动拔线全程 **0 次断连、0 次误切 OTG**；SystemUI `MiuiChargeManager` 识别 `mChargeSpeed=3`，**机主肉眼确认直接出现 `67W Max` 图标/动画**；期间双电芯保持 `100% Full`、`4.442 / 4.444 V`（≤4.45 V）、`28.4 / 29.7 ℃`，PD 合同维持固定 `9 V / 3 A`，双 `SC8551A` 电荷泵严格 `online=0`；拔线重插 Mac USB 后干净清零为 `quick_charge_type=0 power_max=15 apdo_max=0 pd_verifed=0`。
- **14、18（实体 OTG U 盘 + Windows 11 480 Mbps 高速 MTP 双向传输/热插拔实测通过，勾选第 14 项）**：
  1. **实体 OTG U 盘实测（RC87，无线 ADB）**：接入联想 `Thinkplus MU251`（`17ef:38a2`，31.5 GB FAT32 卷标 `LENOVO`），插入到 `StorageNotification` 挂载耗时 **4.9 s**（DWC3→xHCI `0.54 s` + VBUS/USB2 HS `1.41 s` + `delay_use=200 ms` 与 Phison PMAP 控制器自检 `1.70 s` + 脏位 `fsck_msdos` `440 ms` 与 FUSE 挂载 `460 ms`），`MediaProvider` 122 ms 扫描 118 项，拔出干净卸载并自动恢复 `adbd`；无内核异常。
  2. **Windows 11（`10.0.26200 MTPClassDriver/10.0.26100.0`）高速 MTP 根因定位与修复**：
     - [0065-usb-dwc3-elish-disable-usb2-gadget-lpm.patch](../patches/0065-usb-dwc3-elish-disable-usb2-gadget-lpm.patch) 对 `xiaomi,elish` 启用 `snps,usb2-gadget-lpm-disable`（含 DT 与 `dwc3/core.c` C 层兜底），使 `DCFG.LPMCap=0`（`0x00a00808`）、`DCTL.HIRD_THRES=0`、`bcdUSB=0x0200`。
     - RC88 实机在 Windows 11 同线同口执行物理层速度 A/B 对照：相同标准 `mtp,adb (0x2717:0xff48)` 在 `full-speed`（12 Mbps）下 `<1 s` 即进入 `CONFIGURED / On` 并完成 `MTPClassDriver` 握手及文件复制，而在 `high-speed`（480 Mbps）下卡在 `addressed / Suspend`。
     - [0066-phy-qcom-snps-elish-usb2-hs-tuning.patch](../patches/0066-phy-qcom-snps-elish-usb2-hs-tuning.patch) 对照原厂 `elish` DTBO（`stock-dtbo-5640715.dts:16382` `fragment@142`）在 `phy-qcom-snps-femto-v2.c` 仅对 `xiaomi,elish` 的 Type-C `usb2_phy0`（`0x088e3000`）恢复原厂眼图调优序列 `0x6c=0x67`、`0x70=0x28`、`0x74=0x73`。
     - **RC89 Windows 11 实机验收（A-to-C 线接主板后置直出 USB 口；机箱前置延长口衰减过大仅能稳跑 12 Mbps）**：开机默认 `max_speed=super-speed-plus` 与 `high-speed` 480 Mbps 均在 **1 秒内** `CONFIGURED / On`；热插拔（`735.964 s` 拔线 → `737.696 s` 重插）**零“无法识别的 USB 设备”弹窗**，通知栏自动弹出 USB 通知并由机主手动切“传输文件”，`MtpDatabase` 握手 `Windows/10.0.26200 MTPClassDriver`，高速复制 `10 MB` `666.apk` 与重复复制 `Magisk-v31.1.apk` 全程 **0 次 `Operation Canceled (errno=125)`**、**0 次 `wait for SETUP phase timed out`**。
- **12（侧边指纹实机进展与残余现象记录，保留未勾）**：
  1. 机主在 RC89 上完成全新侧边 FPC1540 录入（`13:36:01–13:36:16`，26 步 `rem=25→0` 连续通过，**0 次脏污/重复/低质量报错**，生成 `/data/vendor/fpc/user.db` `332,477 B`）。
  2. 接入 MacBook Pro USB-C 状态下锁屏实测：前 2 次解锁成功（`13:36:18` `coverage=87 quality=43 score=633`、`13:36:22` `coverage=100 quality=38 score=269`），随后连续按压出现 `coverage=91–100`、`quality=35–50`、`score=0..171` 未达匹配阈值，3 s 内满 5 次拒识触发 30 s 锁定（`onError(5)`）。核查确认 `vreg_l4c_1p8` 为 `normal 1800 mV`（父级 `vreg_bob normal 3352 mV`，`vreg_l10a_3p0` 互斥 `num_users=0`）、`gpio23/125` pinctrl 与原厂 `fragment@130–133` 一致、空载 IRQ 304 零风暴、`elish_qseecom` 与 `fingerprint.fpc.so` 零驱动/TEE/sysfs 报错；所有捕获均处于插入 MacBook Pro USB-C 状态（电容式侧边指纹易受共模接地噪声拉低 SNR，`quality` 全程仅 `27–50`），待拔线纯电池状态下复测对比及 Goodix 实物验证。
- **RC89 双镜像真机验收与唯一统一 `.7z` 交付（2026-12-20 13:43–13:48 北京时间）**：
  - **`build/v4/rc89/images/boot_noroot.img`**（SHA-256 `c839183bcbed535f1016a92e0cc2b517ac8889ee1c84819da87c834f229e22f0`）：`fastboot -s e7b9a941 boot` 临时引导成功（`Sun Dec 20 05:18:04 UTC 2026`），`noroot_magiskd=none`、`/debug_ramdisk/{su,magisk}` 不存在、`blur=kawase2`、`earlyGl=12500000`、`vendor.xiaomi.hw.touchfeature.ITouchFeature/default` 在线、4 个签名核心模块全加载、5200 MHz Wi-Fi（648.5 MBit/s HE-NSS2）在线、电池 `100% Full / 4.421 V`、静音 `sys_ringer=38 (0x26)` / `global_ringer=0` / `vol=1/150`，解锁后 `check-upgrade.sh` 返回 `ELISH_KEEP_DATA_CHECK_OK`。
  - **`build/v4/rc89/images/boot.img`**（SHA-256 `8e85fe800e0197304c50326ccdd6ac109d927c3fd7f680036a87c1b1b1614c77`）：恢复临时引导成功，`magiskd` 与 `lspd` 在线、`DCFG=0x00a00808`（`LPMCap=0`）、`DCTL=0x80f00000`、`bcdUSB=0x0200`、`high-speed / configured`、5200 MHz Wi-Fi（648.5 MBit/s）在线、电池 `100% Full / 4.442 V`、静音 `sys_ringer=38 (0x26)` / `global_ringer=0` / `vol=1/150`，解锁后 `check-upgrade.sh` 返回 `ELISH_KEEP_DATA_CHECK_OK`，并已安全息屏（`mWakefulness=Asleep`）待命。
  - **`build/v4/rc89/images/vendor_boot.img`**：SHA-256 `dd89776b1aba21246b8f614a65d2dd6303a88eb795955095a4c7dde166e8b5c1`（`--check-boot` 通过）。
  - **最终候选归档**：`dist/elish-OS4.0.6.0.XPYCNXM-6.18.32-v4-rc89-test.7z`（8,250,444,831 字节 / 7,869 MiB，SHA-256 `d2cbe06ac96f797f2103d9112b7eb1df517cd1e2aec6be97ac74b4c9ff8c2927`，同名 `.7z.sha256`、`7z t`、全部 22 份 `SHA256SUMS.txt` 载荷独立流式校验、`README.md` 与 `docs/RELEASE.md` 逐字节比对、`.sh` 语法与 `.bat` CRLF 全部 `OK`）。已将淘汰的 `rc85`–`rc88` 归档与构建目录移入废纸篓，`dist/` 仅保留 `v3.7z` 基线与最新 `v4-rc89-test.7z`。

## 2026-12-20 12:22 北京时间

**03、05、12、14、15、17、19、22 RC82–RC85 满电 100% 实测通过、67W PD/指纹/蓝牙 HID 根治、LSPosed 完整激活与功能模块验证、RC84 `kawase` 围栏卡死 A/B 根除及 RC85 统一 `.7z` 交付（TODO 7/22，第 15 项恢复勾选）。**
- **03、05（整晚卡 97% 充不满已真机充至 100% Full；原装 67W 防断连修复已合入，待实体 67W 充电头复测）**：
  1. [0061-power-elish-smb5-fv-jeita.patch](../patches/0061-power-elish-smb5-fv-jeita.patch) 对照原厂 `enuma_batterydata` 在 `elish_chargepump_mon` 通过 PM8150B SPMI regmap 恢复非 FFC **4.45 V** 浮充（`0x1070=0x55`，严守 ≤4.45 V）、**4.40 V** 复充（`0x107e:0x107f=0x584e`）、完整软硬件 JEITA 温控（≤-10 ℃ / ≥58 ℃ 停充、48–58 ℃ 4.10 V、`0x1090=0x1f`）及 `TERMINATE_CHARGE` 假截止恢复。实机由 97% 平滑恒压充至 **100% `status=Full`**（4.441–4.442 V，28.2–30.8 ℃）。
  2. [0062-usb-typec-elish-67w-pd-stability.patch](../patches/0062-usb-typec-elish-67w-pd-stability.patch) 与 [pack-display.mjs](../scripts/pack-display.mjs) 将 `xiaomi,elish` 的 TCPM `sink-wait-cap-time-ms` 放宽至 `620 ms`、超时先发 `GET_SOURCE_CAP` 再决定是否 Hard Reset，在源端未声明 `USB_COMM` 时于 `DR_SWAP` 期间屏蔽 `USB_ROLE_HOST`（既允许 67W Mi-PD UVDM 握手又阻止误切 OTG Hub），并在拔线重置时清除陈旧 PDO 缓存。原装 67W 实体充电头待机主插拔复测。
- **12（侧边指纹供电/复位/唤醒对齐原厂，保留 FPC/Goodix 自动识别与互斥，待实体手指复测）**：
  1. [platform.c](../src/qtee/fpc/platform.c) 与 [elish-fpc.dtso](../src/qtee/fpc/elish-fpc.dtso) 对照原厂 `fpc1540.ko` 补齐 `L4C 1.8 V` 高性能模式（`regulator-allow-set-load` / `100 mA`）、`fpc_power(true)` 内标准 `hw_reset` 脉冲及 `fpc_irq()` 中 `pm_wakeup_event(2000)` 唤醒锁（移除错误清零 `fingerdown_wait`），编出签名模块 `build/v4/qtee/elish_fpc.ko`；实机 `lsmod` 确认 `elish_fpc`/`elish_qseecom` 正常加载。实体指纹录入与锁屏多次识别待机主复测。
- **19（蓝牙机械键盘连接卡死与无输入根治，机主已实机确认；触控板手势与睡眠重连待实体复测）**：
  1. 定位到 HyperOS 4 `libbluetooth_jni.so` 打开蓝牙 HID 设备时阻塞等待 AIDL V1 `vendor.xiaomi.hw.touchfeature.ITouchFeature/default`。在 [elish618_bluetooth.c](../src/bluetooth/elish618_bluetooth.c)、[gatekeeper_bt_block.xml](../scripts/ramdisk/vintf/gatekeeper_bt_block.xml) 与 [ramdisk.mjs](../scripts/packaging/ramdisk.mjs) 补齐兼容桩（哈希 `734e11ac1aabda7e8d55c6a8d162630186d35915`），实机 `service list` 在线，**机主实测机械蓝牙键盘成功配对并正常输入文字**。
- **14（macOS 原生零安装 `IOKit/IOUSBLib` MTP/PTP 协议层验证通过；Windows 实机与 OTG 仍待复测）**：
  1. 通过 macOS 原生 `IOKit/IOUSBLib` 工具完成 `mtp,adb` 双向读写（33 B 往返逐字节一致）+ 删除 `OK`，以及 `ptp,adb` 会话与 `Pictures`/`DCIM` 枚举 `OK`。
- **22（Magisk 31.1 + `ZygiskNext v1.5.3` + `LSPosed v2.2.3 (7982)` 完整“已激活”与真实模块注入验收通过）**：
  1. 根因查明原“部分激活”（`HyperOS Runtime 注入失败`）是因 Magisk 内置 Zygisk 不支持 `zn_modules.txt` 对 `/system_ext/bin/hyos_spawner`、`artd`、`installd` 的注入；安装官方 `Dr-TSNG/ZygiskNext v1.5.3`（SHA-256 `186a0a26c9fcb895af1954b42de831433c23d72d1bd0758b986069154359db67`）、关闭 Magisk 内置 `zygisk=0` 并安装随附 `org.lsposed.manager` 后，升级为完整**“已激活”**（`HyperOS Runtime injected` + `Zygisk Next monitor ready`，RC85 重启后持续在线）。
  2. 实机安装并启用两款通用模块验证跨重启真实生效：① `IAmNotADeveloper 1.7.0`（`top.ltfan.notdeveloper`，应用层状态由“模块未激活”变为“正常工作中”，`/data/adb/lspd/log/modules_*.log` 记录 `com.miui.notes` 内 `Settings$Global`/`Secure` 与 `SystemProperties` 实时 Hook）；② `DisableFlagSecure 5.0.1`（`io.github.lsposed.disableflagsecure`，`system_server` 系统层生效，对 `ConfirmLockPassword` `FLAG_SECURE` 页面执行非 Root `shell screencap` A/B 对照由启用前 `21,276 B` / `0.00%` 非黑像素提升至启用后 `54,526 B` / `44.30%` 非黑像素）。验证完成后已卸载两款临时测试模块以恢复默认 `FLAG_SECURE` 保护，保留 `ZygiskNext v1.5.3` + `LSPosed v2.2.3` + `org.lsposed.manager` 运行态。
  3. 同步查明 LSPosed 状态通知栏黑字原因：`lspd` 发布的 `lsposed_status` 使用浅色模式预构建 `RemoteViews`（`contentView=android/0x010900ca`），叠加在 HyperOS 4 深色壁纸半透明卡片上未被 SystemUI 自动反色，可在 `LSPosed Manager → 设置` 关闭“状态通知”或切换深色模式解决。
- **15（120 Hz 流畅度、`composer3` EBUSY 根治，以及 RC84 `kawase` 冷解锁 16.4 s 壁纸卡死 A/B 定位与 RC85 彻底修复）**：
  1. 在 [drm_display.h](../src/composer3/drm_display.h)、[drm_display_present.cpp](../src/composer3/drm_display_present.cpp) 与 [elish618_composer3.cpp](../src/composer3/elish618_composer3.cpp) 拆分 `mixed_frame_count`/`device_frame_count`、在 `present_planes_unlocked()`/`present_slot_unlocked()` 提交前先 `poll(prev_out_fence, 0)` 预排空避免盲发 `-EBUSY` ioctl、收紧重试步进至 `100 us`，并在 RC85 补齐 `present_fd < 0` 时不向 AIDL 非空 `ReleaseFences` 写入 `-1` 句柄且不覆盖 `prev_device_layers_` 的防护（`build/graphics/elish618_composer3` `-Wall -Wextra -Werror` 通过，SHA-256 `21f2189c8a24fc3acc79466cd964c14623efd051d1b38a19aac42f46739b848f`）。
  2. 在 [elish618_common.sh](../scripts/ramdisk/elish618_common.sh) 将 `debug.sf.earlyGl.sf.duration` 调优至 `12.5 ms`；A/B 对照实测证实 RC84 尝试的 `debug.renderengine.blur_algorithm=kawase` 在首次解锁 `2560×2560` 线性 `PassBlur` 上会触发连续 3 次 `drm_sched-ring0` GPU 围栏卡死（5.7 s + 7.6 s + 3.1 s = 16.4 s，`SF-BufferCheck` 挂起 7624/12272 ms、全部 18 个桌面图标 `UserPresentAnimation timeout` 只剩壁纸），RC85 退回 `kawase2` 后上述异常全部归零。
  3. 在 [elish618_adb_guardian.sh](../scripts/ramdisk/elish618_adb_guardian.sh) 为首次 `pm disable-user` 增加一次性标记并跳过已是 `status=speed` 的系统包（移出无 DEX 的 `com.miui.home`），彻底消除息屏后 `MiuiSystemUI.apk` 23 s / 190% CPU / 443 MB `dex2oat64` 重复编译风暴。
  4. **RC85 双镜像真机验收（2026-12-20 11:46–11:51 北京时间）**：
     - **`boot_noroot.img`**（SHA-256 `2b9c156bd76c9fea47071e25452d7c77ef3ffa1c787297fe658fc7cade379c70`）：32 s 开机，`magiskd=none`、`/debug_ramdisk/{su,magisk}` 不存在，`blur=kawase2`、`earlyGl=12500000`、`ITouchFeature/default` 在线、5200 MHz Wi-Fi 6 在线、电池 `100% Full / 4.433 V / 29.6 ℃`，冷解锁与横屏桌面 8×160 ms 掉帧 **66/476（13.87%）**，`ZERO_ERRORS`，`check-upgrade.sh` 返回 `ELISH_KEEP_DATA_CHECK_OK`。
     - **`boot.img`**（SHA-256 `eca49fe3a28548af8b7e4e0178bcd6821bc9ca44ecf087ef19029b71508ed5e4`）：32 s 开机，冷解锁 **137 ms** 显屏、**916 ms** `UserPresentAnimation[completed]` 且 0 围栏超时；横屏桌面 8×160 ms（`MIXED`）掉帧降至 **35/516（6.78%）**（`8ms=462`，`averageFrameDuration=3.884 ms`，`averageRenderEngineTiming=4.578 ms`）；设置 6×160 ms（`DEVICE_ONLY`）掉帧 **0/438（0.00%，98.2% 稳 8 ms，`0.053 ms`）**；抖音 4×160 ms（`STREAM_MUSIC=0`）掉帧 **2/268（0.75%，全硬件平面，`0.220 ms`）**；红果短剧 4×160 ms（`STREAM_MUSIC=0`）掉帧 **22/147（15.0%，`3.435 ms`）**；息屏 18 s 后 `dex2oat_after_18s_sleep=0`；`elish618_composer3` 2400 帧仅 `ebusy=2`（0.083%）；`ZERO_CRITICAL_ERRORS`，`ELISH_KEEP_DATA_CHECK_OK`，电池 `100% Full / 4.442 V / 30.8 ℃`，静音掩码 `sys_ringer=38 (0x26)` / `vol=1/150`。
- **RC85 统一 `.7z` 候选包与清理**：
  - `build/v4/rc85/images/boot.img` SHA-256 `eca49fe3a28548af8b7e4e0178bcd6821bc9ca44ecf087ef19029b71508ed5e4`
  - `build/v4/rc85/images/boot_noroot.img` SHA-256 `2b9c156bd76c9fea47071e25452d7c77ef3ffa1c787297fe658fc7cade379c70`
  - `build/v4/rc85/images/vendor_boot.img` SHA-256 `dd89776b1aba21246b8f614a65d2dd6303a88eb795955095a4c7dde166e8b5c1`
  - `dist/elish-OS4.0.6.0.XPYCNXM-6.18.32-v4-rc85-test.7z`（7.7 GiB，SHA-256 `93d3108368fe6f57e2a5e64b3386845047a1d904f85b7a0ef51970c3127214af`，同名 `.7z.sha256`、`7z t`、包内全部 22 份 `SHA256SUMS.txt` 流式逐字节校验、`.sh` 语法与 `.bat` CRLF 全部 `OK`）。已将旧 `rc81` `.7z` 及过渡目录移入废纸篓，`dist/` 仅保留 `v3.7z` 基线与最新 `v4-rc85-test.7z`。

## 2026-12-20 05:55 北京时间

**13、14、03、05、18 RC80–RC81 5 GHz Wi-Fi 真 WoW `s2idle` 零断连验收、充电/PDPHY/PPS 保活、长充双击亮屏与 USB FunctionFS 规则真机验证（TODO 7/22）。**
- **13（RC80 真机验收通过）**：
  1. [0058-wifi-ath11k-keep-user-regd-across-resume.patch](../patches/0058-wifi-ath11k-keep-user-regd-across-resume.patch) 修复重载固件时默认 `US` 覆盖用户 `CN` 频规导致的 `US → CN` 震荡；[0059-wifi-ath11k-qca6390-wow-s2idle.patch](../patches/0059-wifi-ath11k-qca6390-wow-s2idle.patch) 对 `xiaomi,elish` 清除 QMI `host_cap` 中的非高通平台/内部睡眠时钟/D3cold PME 标志，在 `s2idle` WoW 挂起/恢复时保持 PCI D0 并跳过强制 MHI M3（与 `pcie-qcom` 链路保持 L0/L1 对齐），完整走完 WMI WoW 挂起与唤醒，并修复异常恢复路径 `arvif->list` 重复 `list_del()` 触发 `ath11k_mac_txpower_recalc()` 空指针崩溃。
  2. RC80 镜像 `build/v4/rc80/images/boot.img`（SHA-256 `f3c06ddbea4cfc3559c7ccce79ea2b82b256e57ca1aa0c022f7c6cbc9816c000`）与 RC81 镜像 `build/v4/rc81/images/boot.img`（SHA-256 `223336938c3c886f72d90391c2865d1df352476db563d0968f4be3e6126fba01`）先后真机实测：开机自动连接 `CMCC-六楼1-5G`（5200 MHz，80 MHz HE，720.6–864.8 Mbps），`iw reg get` 全局与 `phy#0` 均为 `CN`；RC81 连续跨越 **27 次真实 `s2idle`**（`suspend_stats/success=27`，总睡眠 `1021942 ms`，0 次设备级 suspend/resume 失败），全程 `carrier_down_count=1`（0 次断连），唤醒后 `ping 192.168.10.1` 4/4 零丢包（均值 10.27 ms），核心进程 `surfaceflinger`/`system_server`/`com.miui.home`/`elish618_touch_settings` PID 均未更换。
- **03、05（充电/PDPHY/PPS 根因修复入 RC80–RC81，原装充电器待复测）**：
  1. [0056-usb-typec-qcom-pmic-pdphy-hard-reset.patch](../patches/0056-usb-typec-qcom-pmic-pdphy-hard-reset.patch) 修复 PM8150B PDPHY 将 `TCPC_TX_HARD_RESET` 错发为 Cable Reset、`PMIC_PDPHY_SIG_TX_IRQ` 缺失 `tcpm_pd_transmit_complete(..., TCPC_TX_SUCCESS)` 回调、Hard Reset 后 PDPHY 状态机滞死、`qcom_pmic_typec` 缺睡眠唤醒及 `tcpm_psy_set_prop` 失败仍发 uevent 等缺陷。
  2. [0057-power-elish-pps-freeze-and-wakeup.patch](../patches/0057-power-elish-pps-freeze-and-wakeup.patch) 将 `elish_cp_pps` 工作队列改为 `WQ_FREEZABLE`、仅在 PPS 直充活跃期持有唤醒锁并补齐 `system sleep pm_ops` 兜底。
  3. [0060-power-elish-pps-keepalive.patch](../patches/0060-power-elish-pps-keepalive.patch)（RC81 已上机运行，原装快充头待机主方便时复测）补齐 USB-PD 3.0 规范要求的 PPS ≤10 s 保活续约：电流/电压进入稳态后每 6 s 续发一次当前 PPS 电压请求，防止稳态快充 10–15 s 后被适配器超时断开。
- **18、21（RC81 触控待机/唤醒、抖音冷启登录态与 WPS/CAJ/中望 CAD 回归通过；长充实体双击/蓝牙音频耳机/OTG 实物与手机扫码复测仍待外部硬件）**：
  1. 源码审计确认 4 处根因：`nt36523` 缺失原厂充电抗噪主机命令（`0x53`/`0x51`）、`NVT_GESTURE` 息屏看门狗触发后不重载固件且异常读不恢复 `EVENT_BUF` 页、`nvt_pm_suspend` 持 `ts->lock` 同步 `disable_irq` 存在 AB-BA 死锁与 `IRQ_DISABLE_UNLAZY` 窗口丢边沿、`ElishTouchSettings` 无超时保护且遇到非 `"1"` 输出会误写 `disabled`。
  2. RC81 已在 `src/kernel/drivers/input/touchscreen/nt36523/`（`nt36xxx.h`/`nt36xxx.c`/`nt36xxx_fw_update.c`）与 `src/touch/ElishTouchSettings.java` 落盘全部修复并重编 `elish618_touch_settings.jar`（SHA-256 `a926d1f925a3659a565882b87bb6ee4dfb8fb1a9ae4a5e4607445950a0d94170`）。
  3. **RC81 真机验证（2026-12-20 05:22–05:52 北京时间）**：临时引导 `build/v4/rc81/images/boot.img`（`Linux 6.18.32-elish Sat Dec 19 20:34:26 UTC 2026`），17 s 完成启动并原锁屏密码解锁进桌面；跨 27 次真实 `s2idle` 后 `/sys/bus/spi/devices/spi4.0/power/wakeup` 持续为 `enabled`，息屏切入 `NVT-ts-spi spi4.0: gesture standby`、唤醒恢复 `scan active, pid=5961 fw=1a`，dmesg 零看门狗与校验报错；抖音（`com.ss.android.ugc.aweme`）冷启 2.57 s 进入主页、滑动 3 条视频零崩溃零 EGL 12300，点击「我」确认冷启保留登录态；红果短剧（`com.phoenix.read`）及 PC 级 WPS（`com.xiaomi.wpslauncher`）、CAJ（`com.xiaomi.cajlauncher`）、中望 CAD（`com.xiaomi.cadlauncher`）均正常冷启并拉起 `MSLGd`/`weston`，零崩溃；双电芯 `bq27z561-0`/`bq27z561-1` 读数稳定（97%、4386/4387 mV、`Good`），`check-upgrade.sh` 返回 `ELISH_KEEP_DATA_CHECK_OK`，`diagnose-shutdown.sh` 全零错误；`NVTCapacitivePen`/`uinput-fpc`/`Xiaomi-Pad-5-Pro Headset Jack`/`A2dpService`/`HeadsetService`/`HidHostService`/`fingerprint@2.1-service` 全部在线。
- **14（RC81 FunctionFS 规则覆盖与 MTP 双向传输真机实测通过，Windows 实机与 OTG 仍待复测）**：
  1. 只读审计 `super.img` 中 `/system/etc/init/hw/init.usb.configfs.rc` 与 `/vendor/etc/init/hw/init.qcom.usb.rc` 确认：正常开机路径（`ro.boot.ramdump=disable`）下的 `mtp`/`mtp,adb`/`ptp`/`ptp,adb` 未检查 `vendor.usb.use_ffs_mtp` 且硬编码不存在的 `mtp.gs0`/`ptp.gs1`，也未清理残留 `f1..f9`。RC81 通过 [init.usb.configfs.rc](../scripts/ramdisk/init.usb.configfs.rc) 与 [pack-display.mjs](../scripts/pack-display.mjs) 打包进 `overlay.d/system/etc/init/hw/init.usb.configfs.rc`，使 `use_ffs_mtp=1` 路径显式清链并绑定 `ffs.mtp`/`ffs.ptp`。
  2. **RC81 真机实测（2026-12-20 05:25 北京时间）**：`dmesg` 证实 `magiskinit` 在第二阶段 `init` 解析前生效覆盖 `init.usb.configfs.rc`：`mtp,adb` 命中新规则第 92 行、`ptp,adb` 命中新规则第 207–216 行（`vendor.usb.use_ffs_mtp=1`），彻底消除旧规则 `mtp.gs0`/`ptp.gs1` 报错；`adb ↔ mtp,adb (0x2717:0xff48) ↔ ptp,adb (0x2717:0xff18) ↔ adb` 切模全通。macOS `libusb` 在 RC81 `mtp,adb` 下完成 131072 字节（128 KiB）随机文件 `SendObjectInfo` → `SendObject` → `GetObject` 读回 SHA-256（`9f58f5359e0f1dc3faa4e528233512d685f8e2a5c2c636f4d219106b0c2eb59b`）逐字节一致 → `DeleteObject` → `CloseSession`。
  3. **RC81 纯 MTP（关闭 USB 调试，`0x2717:0xff40`）真机实测（2026-12-20 06:08 北京时间）**：按真实用户路径 `adb_enabled=0` + `svc usb setFunctions mtp` 切换，`dmesg` 命中新规则第 73–79 行（`ro.boot.ramdump=disable && sys.usb.config=mtp && vendor.usb.use_ffs_mtp=1`），`write UDC` 56 ms 成功；macOS `libusb` 对 `0x2717:0xff40` 完成 65536 字节（64 KiB）随机文件写入 → 读回 SHA-256（`07f36a9f635193bad8d256fe2f4b93ea71456c7f933e657db9355fb9077a6a59`）逐字节一致 → 删除，随后干净恢复 `adb_enabled=1` / `adb`。
- **RC81 构建与统一 7z 候选包**：
  - `build/v4/rc81/images/boot.img` SHA-256 `223336938c3c886f72d90391c2865d1df352476db563d0968f4be3e6126fba01`
  - `build/v4/rc81/images/boot_noroot.img` SHA-256 `c70886edae5a88d1a9cbd43944b164219e4826a522c965169c94419e0b2d1cbc`
  - `build/v4/rc81/images/vendor_boot.img` SHA-256 `794447ad49b6a1e1597215ba901f6171bd7292777c20d789df285ad423493d72`
  - `build/v4/rc81/kernel/nt36523_ts.ko` SHA-256 `6d47b1be337ed92701ce46c8d989622d57cc5d82165fbedd7fd0eaa62a16a35d`（补齐 `system_freezable_wq` 队列与 `nvt_pm_suspend` 排空 SPI 事务）。
  - **免 Root 版真机临时引导（2026-12-20 06:10 北京时间）**：临时引导 `build/v4/rc81/images/boot_noroot.img` 19 s 完成启动并原锁屏密码解锁进桌面，`magiskd` 已停、`/debug_ramdisk/{su,magisk}` 已移除，`elish618_touch_settings` 正常同步 `power/wakeup=enabled`，`ro.elish618.data_profile=k81a-qti-f2fs-a1`、`generation=4`，5 GHz Wi-Fi（5200 MHz）正常连接，只读 `check-upgrade.sh` 返回 `ELISH_KEEP_DATA_CHECK_OK`；验收后已还原临时引导 `build/v4/rc81/images/boot.img`（18 s 启动、息屏静音待命）。
  - 已通过 `go run scripts/packaging/package-v4.go --check-boot build/v4/rc81/images`（含 `overlay.d/system/etc/init/hw/init.usb.configfs.rc` 逐字节校验）、打包链路语法检查，并生成最新单份候选归档 `dist/elish-OS4.0.6.0.XPYCNXM-6.18.32-v4-rc81-test.7z`（8130 MiB，SHA-256 `a884fdf51bafaf4ad132a3d4a7f74090511841386fb93646993d147e0e02e159`，包内 22 份载荷 `SHA256SUMS.txt` 与 `7z t` 校验全部 `OK`），已将过渡 `.tgz` 与旧 `rc73` `.7z` 移入回收站。

**08、13 RC72–RC73 5 GHz Wi-Fi 跨 s2idle 息屏自动重连修复与抖音/红果多集音画实测通过（TODO 7/22）。**
- **13（RC73 修复 s2idle 唤醒撞上 WPA3 `status=53` 后息屏永久失联）**：
  1. RC72 跨真实 `s2idle`（`suspend_stats/success=1`）实测确认：`ath11k_core_resume` 在恢复时先广播一次过渡 `US` 再自动切回 `CN`（`phy#0` 保留 2.4G CH1–13 与 5G CH36–64 / 149–165），但暴露出一条隐藏故障链：唤醒后 2.5 秒首次补扫早于 AP 恢复空扫无候选，21 秒后第二次补扫连接 WPA3-SAE 热点时因旧缓存 PMKID 被拒（`status_code=53`）触发清缓存断连；此时 `elish618_adb_guardian.sh` 的 `WIFI_SCAN_RETRY` 从 `1` 减至 `0` 耗尽，导致息屏下永远不再补扫。
  2. 在 [elish618_adb_guardian.sh](../scripts/ramdisk/elish618_adb_guardian.sh) 将单次断线的息屏退避补扫配额由 1 次增至 2 次（不主动唤醒系统，沿用 20 s / 60 s 节流窗口），覆盖空扫 + `status=53` 清缓存后的自动重连。
  3. **RC73 实机验证**：脚本与运行态哈希一致（`d0d437b9270126ab89d2a3f361772a98866eeae28a6934f89181951d21636864`），临时引导 `boot.img` SHA-256 `bedeaa42b07cfcbb7a3ecba46bc0bcdcf4a8335077919a20a4b37db159c2dbb4`。真实 `s2idle`（`success=1`）唤醒后**全程保持息屏**（`mWakefulness=Asleep`），3.0 s 触发补扫、4.6 s 自动连回 5200 MHz（80 MHz HE-NSS2 864.8/648.5 Mbps），`phy#0` 保持 `CN`（CH12/13 与 CH149 全部可用），1400 B 网关 5/5 零丢包（均值 11.56 ms）。未覆盖高信道 5745 MHz 实连及第三方路由器，对照机验收项全部达标并勾选第 13 项。
- **08（红果短剧与抖音连续多集/回看音画回归）**：
  1. RC72 实机冷启红果短剧（`com.phoenix.read`）推荐流连续上滑 6 集 + 回滑 3 集，再进入 `ShortSeriesActivity` 选集播放页连续上滑 4 集 + 回滑 3 集，16 次切集/回看全部动态出画（`MOTION`），截屏确认画质与字幕完整、无黑屏，44.1 kHz 立体声音轨正常输出。
  2. RC72 实机冷启抖音（`com.ss.android.ugc.aweme`）进入推荐视频流连续上滑 6 条 + 回滑 2 条，8 次切换全部动态出画（`MOTION`），44.1 kHz 立体声音轨正常输出，0 次 EGL 12300，0 崩溃，冷启保留登录态。已勾选第 08 项（仍注明不含原反馈未知片源）。
- **跨多轮唤醒、设备名/外设运行态核查与最新 7z 候选包**：
  1. 实机核查 RC73 上 `ro.product.brand=Xiaomi`、`ro.product.model=M2105K81AC`、`ro.product.marketname=Xiaomi Pad 5 Pro`、`settings global device_name=Xiaomi Pad 5 Pro`、蓝牙名称 `Xiaomi Pad 5 Pro`、抖音本地 `ad_user_agent_sp` 均正确识别 `M2105K81AC`；`HidHostService`、`A2dpService`、`HeadsetService` 均在运行，`NVTCapacitivePen`（`EV=2b`, `KEY=1c01`, `SW=8000`）与 `uinput-fpc` 就绪。
  2. RC73 连续 3 轮定时解绑 USB 休眠唤醒中，双电芯 `bq27z561-0`/`bq27z561-1` 读数稳定（均 98%、4387/4388 mV、3669 + 3691 = 7360 mAh、`Good`/`Normal`），全程保持息屏自动连回 5200 MHz（`phy#0` 保持 `CN`，1400 B 网关 5/5 零丢包），`system_server`/`surfaceflinger`/`com.miui.home` PID 均未更换。
  3. 已同步更新 [RELEASE.md](RELEASE.md) 涵盖 RC71–RC73 全部修复并重新打包 `dist/elish-OS4.0.6.0.XPYCNXM-6.18.32-v4-rc73-test.7z`（8130 MiB，SHA-256 `41b620a1b8e3e9aa79e62104dba46a83b30eb9816de1ba5bbe4efd55d71cdbd4`，包内 22 个载荷与 `README.md` 逐字节一致，`7z t` 校验 `OK`）。按机主要求已清理全部历史 `.tgz` 与旧 RC 包，仅保留 v3 `.7z` 基线与最新 RC73 `.7z`。平板当前运行临时引导 RC73，保持息屏、静音掩码 `0x26`、外放 `1/150`、闹钟 `12/15`、USB 为 `adb`。

  4. RC73 真机验证补充：开启 `console_suspend=N` 复测 `s2idle` 确认 `0052` 生效——当 `alarmtimer` 距离到期不足 2 秒时在 `prepare` 阶段返回 `-EBUSY` 拒绝本次挂起，避免无谓断开 Wi-Fi；只读运行 `scripts/diagnose-shutdown.sh` 正常输出，记录 0 次 `gauge_read_errors`、0 次 `i2c15_pm_errors`、0 次 `late_failures`、0 次 `usb_reset_errors`/`usb_start_errors`/`usb_ep0_errors`、`zero_triplet_runs=0`，`check-upgrade.sh` 返回 `ELISH_KEEP_DATA_CHECK_OK`；核对 6 份 `.sh` 语法及 `.7z` 内 `.bat` 均为 CRLF、统一 `vendor_boot.img` 含 `xiaomi,elish-auto-nt36523` 与 `fcs,fsa4480`。

**13、14、18 RC71–RC72 MTP 切模与弹窗归因、5 GHz Wi-Fi 国家码/802.11d/CH12–13 根因修复及双击亮屏/办公回归（TODO 仍为 5/22）。**
- **14（MTP 切模与“无法使用传输文件”根因）**：
  1. [0054](../patches/0054-usb-configfs-udc-none-unbind.patch) 在 `drivers/usb/gadget/configfs.c` 中将 Android `init.usb.configfs.rc` 写入的 `"none"` 识别为 UDC 解绑并在已解绑时幂等返回，消除 `adb ↔ mtp,adb ↔ mtp ↔ adb` 切模中的 `UDC busy` / `couldn't find an available UDC`。RC71 与 RC72 实机往返切模均无 `UDC busy`；主机 `libusb` 实测纯 MTP（`0x2717:0xff40`，`MS OS 1.0 CompatID=MTP`）与 `mtp,adb`（`0x2717:0xff48`，`CompatID=[if0=MTP, if1=WINUSB]`）双向读写 128–256 KiB 均逐字节一致。
  2. 反编译 `miui-framework.jar`（`MiuiMtpDatabaseImpl`）与 `framework.jar`（`MtpDatabase`）证实：平板端“您所连接的电脑暂时无法使用传输文件”弹窗来自 `MtpDatabase.addStorage()` 发出的 10 秒延迟消息 `MSG_MTP_CONNECTED_FAILED`。只有主机（Windows 媒体传输驱动或 macOS OpenMTP / Android File Transfer）发起标准 MTP `GetDeviceInfo (0x1001)` 才会取消该弹窗；仅插着 macOS 且未开 MTP 客户端，10 秒后就会弹该提示。实机在切换后发 `GetDeviceInfo (0x1001)` + `OpenSession`，等待 11 秒确认无弹窗。
  3. 仍缺 Windows 物理机复插传输与实物 OTG U 盘读写弹出验收，暂不勾选第 14 项。
- **13（5 GHz Wi-Fi 国家码、802.11d 劫持与 2.4G CH12/13 根因修复）**：
  1. RC71 开启 `CONFIG_ATH_REG_DYNAMIC_USER_REG_HINTS=y` 后发现：原厂 `wpa_supplicant` 的 `ISupplicantStaIface::setCountryCode` 通过 `SIOCDEVPRIVATE+1` 下发 `"COUNTRY XX"`，主线内核返回 `-EOPNOTSUPP` 导致 Android `WifiCountryCode` 下发 100% 失败；进而 `ath11k` 退回固件自主 802.11d 扫描（而原厂 `WCNSS_qcom_cfg.ini` 为 `g11dSupportEnabled=0`、`gCountryCodePriority=1`），易被邻居路由器 Country IE 劫持至 `JP`/`DE`/`GB` 导致 5 GHz CH149–165（5745–5825 MHz）全禁用；同时 `ath11k` 与初始默认 `US` 取交集裁掉 `CN`/`JP` 的 2.4 GHz CH12/13。
  2. [0055](../patches/0055-wifi-elish-country-code-and-regd.patch) 仅对 `xiaomi,elish` 响应 `SIOCDEVPRIVATE+1` 的 `"COUNTRY XX"` 转发至 `regulatory_hint_user()`，关闭 `ath11k` 自主 802.11d 扫描，并在切区时跳过与默认 `US` 交集，完整遵循 Android `WifiCountryCode`（不硬编码地区）。
  3. **RC72 实机验证**：开机由 `ro.boot.wificountrycode=CN` 自动触发 `WifiNative: onSetCountryCodeSucceeded: CN` → `Receive onDriverCountryCodeChanged CN`（`setCountryCode failed` 归零），`phy#0` 完整开放 2.4 GHz CH1–13（2412–2472 MHz）及 5 GHz CH36–64（5180–5320 MHz）+ CH149–165（5745–5825 MHz，33 dBm）；动态切换 `JP → US → CN` 全部生效；实机扫描同时发现 5180/5200/5240 MHz（`US`）与 5745 MHz（`CN`）5G 热点；5200 MHz 网关 1400 B 30/30 + 50/50 零丢包（均值 5.8–6.0 ms）、外网 HTTPS 200、Wi-Fi 开关重连自动回连且 `phy#0` 保持 `CN`。仍缺高信道 5745 MHz 实连、跨路由器与长时待机断连观察，暂不勾选第 13 项。
- **18（双击亮屏与办公应用回归）**：
  1. 实机验证 `ElishTouchSettings` 联动 `settings secure double_tap_to_wake` `0 ↔ 1` 实时切换 `/sys/bus/spi/devices/spi4.0/power/wakeup`（`disabled ↔ enabled`）；开启时息屏进入 `NVT-ts-spi spi4.0: gesture standby`，关闭时不进入；`event3` 注入 `KEY_WAKEUP` 唤醒屏幕（`mWakefulness=Awake, mLastWakeReason=6`）。实体手指熄屏双击与实体蓝牙音频/OTG 仍缺实物或人工触控，暂不勾选第 18 项。
  2. 实机冷启并截屏确认 WPS Office（`com.xiaomi.wpslauncher`）、CAJViewer（`com.xiaomi.cajlauncher`）、中望 CAD 个人版（`com.xiaomi.cadlauncher`）均经 MSLG/RDP 正常加载完整桌面工作区并响应。
- **RC72 产物与安全基线**：`build/v4/rc72/images/boot.img` SHA-256 `0951a3d13592ceb913d9e0f3fcec0326689a5fc40bac454fe71f5ff8a6c97559`、`boot_noroot.img` `be1446bfabb294c247d43db3b78120ec5533eeecdb8259be495702c76ebc8e03`、`vendor_boot.img` `794447ad49b6a1e1597215ba901f6171bd7292777c20d789df285ad423493d72`，11 个签名模块全加载，`check-upgrade.sh` 返回 `ELISH_KEEP_DATA_CHECK_OK`。本地候选包 `dist/elish-OS4.0.6.0.XPYCNXM-6.18.32-v4-rc72-test.tgz`（8409.8 MiB，SHA-256 `b798626ad0949e65c6579101ee47caa3956f54a72265cf9a612635908100453a`），仅临时引导未刷写，平板已回桌面息屏、静音掩码 `0x26`、外放 `1/150`、闹钟 `12/15`、USB 为 `adb`。

**15 RC67–RC70 120 Hz 硬件叠加、混合合成与流畅度验收通过（TODO 5/22）。**
- **根因与修复**：
  1. 旧 `elish618_composer3` 将所有图层一刀切回退 GPU `CLIENT` 合成且以 `SCHED_OTHER` 运行在根 cgroup，同时 `debug.sf.disable_backpressure=1` 导致 120 Hz 下连续 `EBUSY` 掉帧。RC67–RC69 在 [drm_display.h](../src/composer3/drm_display.h)、[drm_display_init.cpp](../src/composer3/drm_display_init.cpp)、[drm_display_present.cpp](../src/composer3/drm_display_present.cpp) 与 [elish618_composer3.cpp](../src/composer3/elish618_composer3.cpp) 枚举 SM8250 DPU 全部 8 个硬件平面（4×VIG + 4×DMA），实现全硬件多平面（`DEVICE_ONLY`）与混合合成（`MIXED`，底层壁纸与顶层系统栏走硬件平面、仅旋转层走 `CLIENT`），并按 `(layer_id, fb_id)` 差异精确发放 HWC3 `ReleaseFences`，避免静止层缓冲被提前释放。
  2. 将 `elish618_composer3` 与 `surfaceflinger` 均绑定至 `/dev/cpuset/display-performance`（大核 `4-7`）与 `/dev/cpuctl/display`（[init.elish618.base.rc](../scripts/ramdisk/init.elish618.base.rc)、[elish618_adb_guardian.sh](../scripts/ramdisk/elish618_adb_guardian.sh)），`elish618_composer3` 主线程/Binder/VSync 线程提权为 `SCHED_FIFO` prio 2。
  3. 在 [elish618_common.sh](../scripts/ramdisk/elish618_common.sh) 开启原生 `debug.sf.disable_backpressure=0`，分级设置 120 Hz 预算：`late.sf=5.5ms`、`early.sf=6.5ms`、`earlyGl.sf=13.5ms`（实测 RC69 收紧 `late.sf=3.5ms` 会导致 video-mode DPU 丢帧反增，RC70 恢复 `5.5ms` 并放宽 `earlyGl.sf=13.5ms` 以打断横屏旋转合成的 `EBUSY` 连锁延迟）。
  4. 在 [elish618_early.sh](../scripts/ramdisk/elish618_early.sh) 与 [elish618_adb_guardian.sh](../scripts/ramdisk/elish618_adb_guardian.sh) 设置 `/proc/sys/vm/page-cluster=0`（关闭 zram 多页预读）与 `/sys/kernel/mm/lru_gen/min_ttl_ms=1000`（保护 1 s 活跃工作集，降低切换 refault 抖动）。
- **构建产物与运行核对**：`build/graphics/elish618_composer3` SHA-256 `d82dec930f41188a38c0f5bdd75c16e61e86ab5c1235667d8d9fb986a435aaa2`，RC70 临时 `boot.img` SHA-256 `7effc8c402f865b51e3621b366999594d8a058e36ddb729dbfa3ef63b814ebf2`。实机确认 `surfaceflinger` 与 `elish618_composer3` 均在 `/display-performance`，`page-cluster=0`、`min_ttl_ms=1000`、`watermark_scale_factor=300`、`min_free_kbytes=65536`。
- **实机双口径验证（对照机 elish / CSOT + FPC，ROTATION_90，铃声静音 `0x26`）**：
  - **口径 1（`scripts/measure-settings.mjs` 首次解锁与视频热返回）**：
    - 首次解锁 `home`（`WARM`）：首帧输入送显 **1565.1 ms**，设置最长帧 **430.68 ms**、SystemUI **47.07 ms**，三段滚动 P50/P95/最大 = `8.33/8.34/16.67`、`8.33/8.34/33.33`、`8.34/16.67/33.33 ms`。
    - `douyin` 热切回设置（`HOT`）：首帧输入送显 **1245.2 ms**，设置最长帧 **219.85 ms**、SystemUI **37.60 ms**，三段滚动 P50/P95/最大 = `16.67/16.67/16.67`、`8.33/8.34/33.33`、`8.33/8.34/25.00 ms`。
    - `hongguo` 稳定热切回设置（`HOT`）：首帧输入送显 **1408.6 ms**，设置最长帧 **181.12 ms**、SystemUI **14.51 ms**，三段滚动 P50/P95/最大 = `8.33/8.34/8.34`、`8.33/8.34/16.66`、`8.33/8.34/8.34 ms`。（注：红果首次冷启后 4 秒内进程正触发 `gcblocker: too long GC blocking: 3000` 时立即切设置，偶发单帧 591.60 ms / 2816.9 ms，属红果冷启 GC 竞争，冷启完成即恢复 181 ms / 满帧 8.34 ms）。
  - **口径 2（贴近真人的 160 ms 快速惯性滑动与多应用切换）**：
    - 设置 6× 160 ms 快滑：全 `DEVICE`（`clientCompositionFrames=0`），`missedFrames=6/594`，`averageFrameDuration=0.182 ms`，`RenderEngine=0.000 ms`，`gfxinfo` P50/P90/P95 = `5 / 12 / 15 ms`，`Janky frames=0.33%`（5/1508）。
    - 抖音 4× 160 ms 快滑切视频：全 `DEVICE`（`clientCompositionFrames=0`），`missedFrames=1/308`，`averageFrameDuration=0.218 ms`，`RenderEngine=0.000 ms`。
    - 横屏桌面 8× 160 ms 快滑：`MIXED` 混合合成生效（壁纸/状态栏/导航栏走硬件平面，仅 `ROT_90` 桌面走 `CLIENT`，截屏核对透明叠加无异常），`missedFrames` 从 RC68 的 **492/579** 降至 **119/579**，`present2present` 88%（509/579）稳在 8 ms（120 Hz）。竖屏桌面（`ROTATION_0`）全 `DEVICE`，`averageFrameDuration=0.842 ms`、`RenderEngine=0.000 ms`。
    - 红果短剧 4× 160 ms 快滑切集：`missedFrames=14/271`，`averageFrameDuration=2.878 ms`，且连续 5 集来回切换（`ep1→ep2→ep3→ep2→ep1`）动态帧全部正常出画（`diff=500/500`，截屏确认视频清晰无黑屏）；抖音强杀冷启登录态保留且连续 3 条视频全部出画。
  - **无回归检查**：原密码首次解锁 CE 可用、`check-upgrade.sh` 返回 `ELISH_KEEP_DATA_CHECK_OK`、5200 MHz Wi-Fi 在线（864.8 Mbps）、8 颗 CS35L41 功放就绪、温控正常（CPU 41–45 ℃、电池 31.2 ℃）、静音掩码 `0x26`、0 crash。
  - **本地统一候选包（RC70，未发布）**：`dist/elish-OS4.0.6.0.XPYCNXM-6.18.32-v4-rc70-test.tgz`（8409.8 MiB，整包 SHA-256 `9fbbe77c97d96f32eb3d59d89253b4a1f40acc2dfbc934f05dc930d22e12cd74`，同名 `.sha256` 校验 `OK`），包内 22 个载荷校验清单、`boot.img` / `boot_noroot.img` / `vendor_boot.img` / `README.md` / `check-upgrade.sh` 与工程产物逐字节一致；未执行持久刷写，普通重启回 v3，平板已回桌面息屏、静音掩码 `0x26`。

## 2026-12-19 18:25 北京时间

**12 RC66 双厂指纹交接与互斥修正，未验收 Goodix 实物与录入手指。** [elish618_fingerprint.sh](../scripts/ramdisk/elish618_fingerprint.sh) 改为独立处理 FPC 与 Goodix 节点权限，不再因一厂授权失败连带阻断另一厂启动 `vendor.fps_hal`；[platform.c](../src/qtee/fpc/platform.c) 与 [goodix.c](../src/qtee/fpc/goodix.c) 在 `fingerdown_wait_store` 增加互斥检查，`goodix_open` 先查 `device_may_wakeup` 避免重复注册唤醒源返回 `-EEXIST`，卸载时仅撤销自身通过 `goodix_wakeup_added` 新增的唤醒源。交接/供电/唤醒 64 组模拟与脚本 27 组模拟全部通过。

构建产物 `build/v4/qtee/elish_fpc.ko` SHA-256 `44a83bdf58ce469020a396025860c6f6810a8b031deb0f4dd5ec8e6d7b413d16`，临时 `boot.img` SHA-256 `14b6c0780a0c7ebb1f2b9be5ee8e81dd4364e50d5cd7793e13a40733ba8775dd`。18:31 北京时间对照机（CSOT + FPC）验证：运行脚本与模块哈希与本地一致，`vendor.fps_hal=running`、`persist.vendor.sys.fp.vendor=fpc`，`irq`/`wakeup_enable` 为 `600`/`200 system:system`；`regulator_summary` 确认 `vreg_l4c_1p8` `use_count=1`（1800 mV）与 `vreg_l10a_3p0` `use_count=0`（3000 mV）互斥；`HAL deaths: 0`、`authStartedFor(userId=0, sensorId=0, requestId=2)`；原密码首次解锁 CE 可用、`check-upgrade.sh` 返回 `ELISH_KEEP_DATA_CHECK_OK`，5200 MHz 在线，静音掩码 0x26、温控 0、功放保护就绪、0 crash。未实测 Goodix 模组及真实按压录入解锁，完整本地包仍是 RC64，普通重启回 v3。

**10 RC65 模拟耳机快速插拔，未验收实物。** [0053](../patches/0053-elish-mbhc-typec-edge-order.patch) 修正 Type-C 插入与拔出共用一个异步检测任务时的事件合并。先完成前一边沿，再设置下一次检测方向，保留实际 ADC 校正；卸载时先停止机械中断，在锁外取消检测，最后清理按键延迟任务。来源对照：[Linux wcd-mbhc-v2.c](https://github.com/torvalds/linux/blob/v6.18/sound/soc/codecs/wcd-mbhc-v2.c)。取构建源的 Type-C 回调和检测方向翻转片段，以内存寄存器、单任务排队模型模拟连续 2–8 次插拔及全部相邻任务执行时机。254 组中旧逻辑 247 组存在合并、42 组最终方向错误；修正后均为 0。未模拟真实阻抗、IRQ 并发或听感。

构建的 CSOT、BOE 及统一 ABL 树均包含 FSA4480、音频配件标志、编解码器 mode-switch 及正确引用。临时 `boot.img` SHA-256 `4b5bce48f757e98c253cd6c5adf647888a759d8101d6d41e1801469bd6c744ff`，Build ID `de6d51d3f85ac63e7ff7bf695506184c2854a6dc` 与运行内核一致。真机仍用 v3 `vendor_boot`，运行树没有新增的编解码器 mode-switch，故此次不能验证 0053 的 Type-C 路径。仅普通 USB 数据连接下，解锁前后 Headset Jack 均为 `0000`，策略未列出有线耳机，媒体路由 speaker、1/150，铃声与通知静音，功放保护就绪。未播放测试音。原密码解锁、返回桌面息屏，系统进程未换，温控 0，5200 MHz 在线，未见新增崩溃。普通重启回 v3，完整包仍是 RC64。

## 2026-12-19 18:16 北京时间

**07、17 RC64 保数据预检和本地包。** 对比 v3 和 RC64 的两种 boot，原厂 QSEECom、Keymaster、Gatekeeper 入口一致。现在[来源预检](../deploy/fastboot/check-upgrade.sh)检查 init PID 前后一致、命令行首项及运行状态，拒绝残留软件服务定义；检查七个分区的 dm 名称、唯一底层设备、实际 EROFS 挂载路径及物理 super 分区名。对照机普通 ADB 读到七个 dm 均只依赖 sda29。未使用 root 读取凭据；进程参数不是密钥来源证明。系统不带 bootctl，普通 shell 无权访问 `/metadata/ota` 内容，未映射的更新仍需机主确认。

**隔离验证。** 在 Android shell 替代部分命令输出，模拟无标记旧基线、同档案 v5→v5 放行；v5→v4、软件认证服务停止中、路径不符、PID 更换、错指分区、叠加映射、混合依赖、未挂载均拒绝。另在宿主替换解包输出，错误入口、缺少启动指令、混入软件服务、重复服务均被[打包器](../scripts/packaging/package-v4.go)拒绝。没有真实 v5 升级或历史凭据迁移。

**真机及归档。** `dist/elish-OS4.0.6.0.XPYCNXM-6.18.32-v4-rc64-test.tgz` 整包 SHA-256 `be5c28d20b651c5f6a0929dd2e74b7f4632cd06bb0562ff7416157bd625e1507`，同名 `.sha256`。独立解包核对清单全部 22 个载荷；包内 `boot.img` 与临时引导 RC64 一致，说明和预检与工程文件逐字节相同。包内脚本在 CSOT + FPC 已首次解锁的 RC64 上只读运行，返回 `ELISH_KEEP_DATA_CHECK_OK`，未执行刷写入口。原 `vendor_boot` 和 `super` 仍在使用，普通重启回 v3。没有发布，功能通过数仍为 4/22。

## 2026-12-19 18:09 北京时间

**01、02、13 RC64 息屏补扫。** 仅在已有连接丢失、PNO 已暂停、有补扫额度但尚须确认未再次挂起时，将下一次属性等待从 4 秒缩短为 1 秒。其他窗口仍为 4 秒，不注册唤醒闹钟。模拟守护脚本的限频分支，跨挂起重新确认，十个输入点仅在第 12、32、72 秒扫描。实际运行的等待程序及守护脚本散列与本地一致。临时 boot SHA-256 `b9c07545679dabb240495d038ff59f363e9d107243fc84277a13608267e2f332`，运行内核与 RC63 一致，无诊断调用链。

18:03:40 原密码解锁后息屏，临时解除 USB 数据连接，保留线缆。定时器经过 121196 ms，活动 42024 ms，实际睡眠 79172 ms，与系统 79173 ms 差 1 ms。3 次成功、3 次冻结中止、0 次晚期失败。18:04:35.556 无线服务收到断线，36.796 补扫，40.229 关联。18:05:35.554 再次收到断线，中途又挂起。41.543 最终定时器返回，42.707 补扫，46.063 关联，46.593 首次网关应答，随后 1400 字节 5/5。重建网络前无 wlan0 路由表，首次有路由时仍报不可达，不能按关联时间计算可用时刻。启动至测试后 IdleMaint 累计 20384 ms。仅限当前 5200 MHz AP，非连续联网验收。

18:06:24 第二轮定时器经过 122308 ms，活动 12314 ms，实际睡眠 109994 ms，与系统 189167−79173 ms 相符。IdleMaint 累计不变。新增 4 次成功挂起，所有失败计数不变。18:06:35.555 收到断线，跨挂起期间没有额外补扫。18:08:26.537 定时器返回，27.746 补扫，31.143 关联，31.673 首次网关应答，随后 5/5。两轮末次唤醒以定时器返回为起点，补扫分别耗时 1.164/1.209 秒，首次网关应答 5.050/5.136 秒，不含更早的断网时间。未验证公网和其他 AP。两轮系统 2127、合成器 1692、桌面 3570 未换，无 crash 记录。临时程序已移除，USB 已恢复 ADB，息屏、静音掩码 0x26、温控 0、功放保护就绪。普通重启回 v3。

**RC63 独立诊断对照。** 临时镜像 `cebf2b802f7d9e559a431cd7ef3b7e0e16477d91fee8d00a86311e8164b82397`，只在关闭控制台挂起调试时观察设备挂起阶段首个唤醒调用链。30 秒、双定时器、120 秒三个窗口真实睡眠 25247、17659、113084 ms，合计与 SystemSuspend 差 1 ms。最后一轮进入 3 次 idle_wait，IRQ 128 唤醒，均见 timerfd 事件及 MHI 重新上电。17:59:49.528 末次定时器返回、56.481 补扫，18:00:07 确认网关 5/5。未复现 RC63 上一次 suspend_late 失败，不据此认定其根因。`console_suspend` 已还原 Y，临时采样器已移除，构建卷 `wakeup.c` 还原后哈希与原件一致。等待时间单列，不按墙钟计算工时。

## 2026-12-19 17:48 北京时间

**01、02、13 RC63 修复临近闹钟取消挂起时的无效断网。** [0052](../patches/0052-elish-alarm-before-wifi-suspend.patch) 仅在 elish s2idle 且有 RTC 时于设备 prepare 阶段检查已排队的唤醒闹钟。距到期不足两秒时沿用原两秒唤醒保护并返回 `-EBUSY`，让框架稍后重试。没有改变闹钟期限、消耗 freezer_delta 或绕过最终 suspend 检查。临时 boot SHA-256 `3bec43fb303d05077bb0cbb311f732ecc41785556cb860b0af2ec202c8a73574`，运行内核与 vmlinux Build ID 均为 `4af230a1ea36f6d753830406d9b679f4dafdb1d3`。

|同一平板、原密码首次解锁后息屏，前 5 秒保持活动|经过 / 实际睡眠 ms|临近闹钟检查|载波下降计数|恢复 USB 后|
|---|---:|---|---|---|
|RC62 6.5 秒|6504 / 0|设备挂起阶段才拒绝|3→4|未连接，随后重连|
|RC63 6.5 秒 17:46:38|6501 / 0|prepare 拒绝|1→1|网关 4/4|
|RC63 30 秒 17:47:27|32498 / 21576|进入实际睡眠|1→2|17:47:32.381 自动补扫，17:47:42 已连 5200 MHz，网关 5/5|
|RC63 6.5 秒 17:48:18|6502 / 0|prepare 拒绝|2→2|网关 4/4|

RC63 第一次短闹钟另有 1 次冻结中止。30 秒窗口内成功 2 次，睡眠时长与 SystemSuspend 一致，另有 1 次 `suspend_late` 失败，最后设备名为空，errno −16；未见 I²C15 或特定设备回调失败信息，不据此指定驱动。真实深睡仍由 0016 主动断链；没有覆盖晚于 prepare 才出现的闹钟、其他 AP 或无外部供电长待机。恢复纯 ADB 后清理定时器，系统 2240、合成器 1730、桌面 3587 未换，温控 0，功放保护就绪，静音掩码 0x26。普通重启回 v3。未扩大验收范围，完整压缩包仍为 RC60。

## 2026-12-19 17:43 北京时间

**01、02、13 RC62 已复现未睡眠却断网。** 17:42:34 左右，系统息屏且 5200 MHz 在线。只临时解除 USB 数据连接，`CLOCK_BOOTTIME_ALARM` 定时 6.5 秒，最初 5 秒保持活动以完成解绑。内核单调时间 300.514555 秒开始挂起，300.602680 秒 wlan0 主动断开，300.708859 秒 alarmtimer 拒绝挂起，300.869109 秒退出。两时钟均经过 6504 ms，实际睡眠 0，成功次数保持 2，设备挂起失败 2→3，载波下降 3→4，恢复 USB 时仍无载波。随后自动连回。不是 AP 踢下线或重启。此定向测试不代替长待机。

**01、14 RC62 跨挂起 MTP。** [0051](../patches/0051-elish-usb-attachment.patch) 区分 Type-C 连接与暂时停止取电。仅在本机指定 TCPM 端口报告脱离时兜底断开 android0，不再因霍尔等无关通知查询两颗泵。未改协议、保护或充电流程。抽取新通知函数，用供电回调及并发状态替身检查 128 组通过，未在实机注入硬复位。临时 boot `8628846294eea0472b4becfe21baa9daf7eb209e7934d9f628c8dc06b3c6c09f`，Build ID `2cc73357bbcca9bd3ea14898584075e5224e6a13` 与运行内核一致。

macOS 通过 libmtp 上传 134217765 字节中文名测试文件，31.09 MiB/s。切回 ADB，17:39:03.621–59.092 临时解绑 USB 数据，22 秒和 54 秒设置闹钟。实际 55471−25548=29923 ms 睡眠，与 SystemSuspend 一致。成功 2、冻结中止 1、alarmtimer 拒绝 2，无 late 或恢复失败。两轮分别于 17:39:33.960 和 17:40:05.828 自动补扫，17:40:11 重新连上 5200 MHz，网关 5/5。系统 2240、合成器 1768、桌面 3473 未换。原密码解锁，再开 MTP，重新枚举下载 34.55 MiB/s，逐字节一致，三处 SHA-256 `69797ed6a3e947c923fe3a35904a1968b3c4262dc22b071204aab6a929ac6eec`。经 MTP 删除并验证自建文件不存在。已恢复 ADB，端口 present=1、UDC configured、android0 CONFIGURED、温控 0、保护就绪。未物理拔线，非 Windows 或 OTG 验收。

## 2026-12-19 17:30 北京时间

**01、02 RC61 临时引导，未验收低电。** [0050](../patches/0050-elish-gauge-status-snapshot.patch) 修复 GL56K251 轮询在新 SOC 发布前用上一轮 SOC 判满的问题。实时 STATUS 仍读取电流与标志，查询期间串行化同一电芯的轮询。未改 FD、RCA、温控、截止条件或汇总权重。提取构建源中实际状态分支，模拟两类芯片、实时/轮询、新旧 SOC 各 −1 至 100、FC、外接供电标志及电流正负和零，499392 组符合预期；与旧判断有差异的 202 组均为该芯片轮询、FC 未置位、有外部供电、零电流、新旧 SOC 仅一方达 100。不是实测充电。

`boot.img` SHA-256 `5b14d6cac9aea5b9f2d05b531c44b9a41a244a5947f795c5647b8811ed75f954`，运行内核与 vmlinux Build ID `bd08049e3a084f12cc99164d03dd3ca738bdfafc` 一致。17:29:35、41、47 并发读两芯和汇总，均为 Good、Normal、99%，3690000 + 3710000 = 7400000 µAh 与框架一致。温控状态 0、无 override。原密码首次解锁，CE 可用，只读升级预检通过，系统、合成器与桌面 PID 不变，无 crash 记录，回桌面息屏，静音掩码 0x26。未观察实际跨 100% 边界、低电及长待机，不能据此归因外部反馈。完整本地包仍是 RC60，普通重启回 v3。

## 2026-12-19 17:23 北京时间

**13 RC60 修复飞行模式手动启用 Wi-Fi 时漏补扫。** [Android 17 WifiSettingsStore](https://android.googlesource.com/platform/packages/modules/Wifi/+/refs/heads/android17-release/service/java/com/android/server/wifi/WifiSettingsStore.java)以 `1` 和 `2` 表示开启。旧守护脚本只认 `1`，现同时接受 `2`；抽取分支在设备 shell 模拟 `0/1/2/3/null/空值`，仅 `1/2` 请求扫描。运行脚本 SHA-256 与源码一致：`3bdff4600dfe1ddb0830cf324040d8cb3d1fdc3078826f106afca29b51f27cf5`。

真机首次解锁前息屏，飞行模式开启后 `wifi_on=3`，supplicant 停止。17:20:34.614 通过系统开启 Wi-Fi 后为 `2`，35.461 WifiService 收到 uid 0 补扫，40 秒时已连接 5200 MHz，1400 字节网关 5/5。关闭 Wi-Fi、退出飞行模式、恢复普通开启 `1`，17:21:01.060→01.901 收到补扫，同频网关 6/6，蓝牙 ON。首次解锁后 PNO 标志恢复 true，回桌面息屏后 false。挂起数 0，此轮不验证跨深睡不断网、跨热点或未发现的信道。

**07、17 本地候选，未发布。** `dist/elish-OS4.0.6.0.XPYCNXM-6.18.32-v4-rc60-test.tgz` 和同名 `.sha256`，整包 `7c890e74e838a1fa4da60e2493c4e5497541ef4ff731a5080608ed526db7a483`。独立流式解包核对 22 个载荷、清单和整包散列，包内 boot 与临时引导的 `84980b2684cbd8d2c92f3c0b5df4b11db2c9b0427abf8ca2a3bddab912e52845` 一致。RC60 未首次解锁时只读预检退出 1；原密码解锁 CE 后返回 `ELISH_KEEP_DATA_CHECK_OK`。未迁移旧凭据，未持久刷写，也未验证其他屏幕和指纹模组。普通重启回 v3。17:23 已回桌面息屏，铃声与通知静音，媒体 1/150，闹钟 12/15。仍为 4/22。

## 2026-12-19 17:18 北京时间

**15 预读对照未改善，不采用。** 第三次临时引导相同 RC59，原密码首次解锁后约 6 秒只读设置 APK 和 ART 已编译文件，约 360 ms 完成。解锁后约 15 秒 WARM 1388 ms、首次输入送显 1670 ms、Wi-Fi 分栏最长帧 541.68 ms，输入处理前 268.41 ms、遍历 268.14 ms。72.0–72.5 秒主线程仍有 126 次主缺页，全机启动以来直接扫描 16715 页。17:17 全机换入 25624 页，其中预读 719、命中 413，未见足够证据支持关闭 zram 预读。未改变交换策略，已移除临时采样器。17:17 息屏，系统、铃声、通知静音掩码 `0x26`，媒体 1/150、闹钟 12/15。

## 2026-12-19 17:15 北京时间

**15 RC59 未通过。** [Android 17 预热配置](https://android.googlesource.com/platform/frameworks/native/+/refs/heads/android17-release/services/surfaceflinger/SurfaceFlinger.cpp)和[图层组合](https://android.googlesource.com/platform/frameworks/native/+/refs/heads/android17-release/libs/renderengine/skia/Cache.cpp)对照：恢复预热，排除普通图片、裁切、边缘扩展和 RC57 三类调暗组合。两次仍生成 163 个着色器，耗时 4126/4230 ms，动画等待 3389/3445 ms。第一次 159 次管线编译合计 3556 ms；首开设置时两次仅见 3.28/3.13 ms 新编译。小米另有 Dolby HDR 预热，日志显示 TP10 分配失败跳过，不能将剩余耗时都归于它。临时 boot SHA-256 `4d379a06422aac664f2b6cd42d9d58eec9ebdd3031233e9d6d8f38247da3d785`。

|轮次与来源|启动命令 ms|手势首送显 ms|设置 / SystemUI 最长帧 ms|滚动 P95 ms|滚动最大 ms|
|---|---:|---:|---:|---:|---:|
|1 桌面 WARM|1326|1582.5|438.60 / 35.90|16.67 / 16.67 / 8.34|41.67|
|1 抖音 HOT|356|1247.6|227.31 / 6.38|16.67 / 8.34 / 16.67|41.67|
|1 红果 HOT|642|1841.0|436.13 / 18.63|16.67 / 8.34 / 16.67|58.33|
|2 桌面 WARM|1365|1583.4|481.58 / 19.37|8.34 / 8.34 / 16.67|83.33|
|2 红果 HOT|356|1473.4|245.29 / 26.50|16.67 / 8.34 / 16.67|100.00|
|2 抖音 HOT|449|1218.4|333.89 / 18.80|16.67 / 16.67 / 25|66.67|

两次首次解锁后约 15 秒，竖屏左栏。最长帧均属 Wi-Fi 分栏，第一轮开始绘制前 432.89 ms；第二轮输入处理前 250.51 ms、遍历 221.68 ms、绘制至完成约 9.37 ms。第二轮前台主线程 68.7–69.1 秒内约 205 ms 运行、26 ms 排队、124 次主缺页，见页等待、EROFS 解压、Binder 和 futex；当时全机直接回收计数 0。不能将整帧归为磁盘或 GPU 阻塞。设置已是 ART speed，旧版 iorapd 已停，但系统仍请求缺失的 `/dev/iorap_dev`。尚未证明预读收益。

**08、10、13 旁证。** 两轮抖音与红果均有 44.1 kHz 立体声音轨，红果换集和回看各轮 6 对中心像素变化 14.3%–78.3% / 26.4%–76.0%，抖音各轮 3 对变化 21.0%–34.5% / 15.8%–33.6%。5200 MHz 网关各 6/6，载波下降计数均维持 1；无崩溃记录，温控状态 0，功放保护就绪。只用临时引导，未听测。

## 2026-12-19 17:03 北京时间

**15 仍未通过。** RC55 启动时 SurfaceFlinger 预热 186 个着色器用时 4708.69 ms，其中 181 次管线编译合计 4073.58 ms。预热在开机 21.291 秒结束，首个非黑帧在 21.312 秒出现。RC57 仅排除三类调暗图层，仍需 4404.53 ms，动画等待 3669.45 ms。RC58 关闭预热，两次均未见启动缓冲等待，按同一时钟段的 preload_start 校准，首非黑帧为开机后 17.374/20.539 秒，距 preload_start 478/398 ms。代价是首次打开设置各有一次 102/107 ms 的新编译，第二轮红果 107 ms，回桌面至息屏又有 122/110/93 ms，不能仅凭开机改善接受此方案。

RC58 两次临时引导，原密码首次解锁约 15 秒后竖屏操作。下表均为毫秒，滚动顺序下、上、下。

|轮次与来源|启动命令|手势首送显|设置 / SystemUI 最长帧|滚动 P95|滚动最大|
|---|---:|---:|---:|---:|---:|
|1 桌面 WARM|1301|1688.1|457.63 / 60.15|16.67 / 16.67 / 8.34|50|
|1 抖音 HOT|361|1429.8|181.96 / 7.13|16.67 / 8.34 / 8.34|41.67|
|1 红果 HOT|618|1391.5|444.40 / 65.14|16.67 / 8.34 / 16.67|25|
|2 桌面 WARM|1224|1658.5|486.01 / 58.06|8.34 / 16.67 / 8.34|41.67|
|2 红果 HOT|473|1383.6|331.88 / 15.52|25 / 8.34 / 16.67|41.66|
|2 抖音 HOT|441|1275.3|343.55 / 7.01|16.67 / 16.67 / 25|33.33|

**08、10、13 旁证。** 第二轮红果换集回看 6 对中心像素变化 61.7%–80.6%，抖音 3 对为 31.9%、32.1%、0%，静帧不等于黑屏。均见 44.1 kHz 立体声音轨。16:59:45 抖音 SurfaceTexture 废弃后暂停又开播，46.950–47.549 混音器连续 31 条欠载日志属于同一段，48.202 音轨重启，累计欠载 30194 帧。未见同时段 ALSA xrun 或 SF 编译，未确定原因，不据此判断听感。5200 MHz 网关 1400 字节 150/150，平均 19.269 ms，最大 170.019 ms，carrier_down_count 保持 1。温控、功放保护正常。17:03 息屏，铃声与通知静音，媒体 1/150，闹钟 12/15。

临时 boot SHA-256：RC57 `c8bb6f42dc933d0be25b740e13cccd0a622b22528b5c9797337c0a5b2503c657`；RC58 `06ae5c7c960df41d933319d5418ac848ed200e743572f6da00345857d9f4bd75`。普通重启回原 v3。

## 2026-12-19 16:42 北京时间

**15 已退回 RC55。** RC56 虽然降低了全屏 GPU missed 计数，但首开、红果切回各有一段 P95 为 25 ms。16:41:35 临时引导 RC55，实机应用/SF 预算 8/7.5 ms，GPU 背压开关回到 0；铃声与通知静音、闹钟 12/15、媒体 1/150，息屏后 5200 MHz 已连接。RC56 的 BootAnimation 有 3952.71 ms 缓冲等待，回退后 RC55 也有 4043.23 ms，同一时间 Composer3 记录首个非黑帧、跳过 0 个黑帧，不能把启动等待归因于该开关。

**测量与对照。** [测量脚本](../scripts/measure-settings.mjs) 以设置收到的手势事件及帧时间为准。RC54 横屏从红果返回，`am start -W` 返回 246 ms，但约 540 ms 时的手势只有系统监视器收到，约 1.1 秒才完成转场。因此热返回等待转场结束才输入，等待时间计入总耗时。`input swipe` [按 Android 17 实现](https://android.googlesource.com/platform/frameworks/base/+/refs/heads/android17-release/services/core/java/com/android/server/input/InputShellCommand.java)最高 120 Hz，每个事件等待处理完成。一次 900 ms 拖动实际可只有 54 个 MOVE。另用临时异步输入作对照，按 120 Hz 每段发 109 个事件；已移除工具。两类都不是实体手指采样。

竖屏设置左栏连续上、下各两次，RC54/55/56 同步注入超过 17 ms 间隔分别为 2/278、1/374、4/327，异步为 1/418、4/404、1/407。对应的同步实验全屏 GPU missed 增量为 381、65、8，包含采样间隙和其他图层，不是应用实际丢帧数。早期异步实验曾在进程退出后才读取，环形记录只剩末尾数帧，已作废；此处在手势结束立即采集，每段有效跨度至少 750 ms。

**15 RC54–56，仍未验收。** 只临时引导。下表为竖屏首次解锁约 15 秒后启动设置，以及视频应用切回设置的独立窗口，单位 ms。首次输入送显为启动请求前至设置主窗口收到本次 DOWN 后首个带输入 ID 的帧送显，起点约有 10 ms 精度。每段为左栏 900 ms 按住滚动，只统计实际 DOWN 至 UP。RC54 视频返回的旧横屏样本没有按这套窗口截取，不混入竖屏对照。

| 候选与来源 | 启动状态/系统返回 | 首次输入送显 | 设置/SystemUI 最长帧 | 下、上、下 P95 | 最长间隔 |
| --- | --- | ---: | --- | --- | ---: |
| RC54 桌面 | WARM 1212 | 1406.7 | 496.89 / 45.88 | 25.00 / 8.34 / 16.67 | 66.67 |
| RC55 桌面 | WARM 1077 | 1481.6 | 493.11 / 68.74 | 16.67 / 8.34 / 16.66 | 66.67 |
| RC55 抖音 | HOT 318 | 1338.4 | 187.04 / 6.82 | 25.00 / 16.67 / 16.67 | 25.00 |
| RC55 红果 | HOT 775 | 1976.8 | 445.10 / 22.16 | 16.67 / 8.34 / 8.34 | 50.00 |
| RC56 桌面 | WARM 1071 | 1285.9 | 477.31 / 56.35 | 25.00 / 8.34 / 8.34 | 75.00 |
| RC56 抖音 | HOT 358 | 1464.3 | 251.49 / 31.17 | 16.67 / 8.34 / 8.34 | 16.67 |
| RC56 红果 | HOT 704 | 1931.0 | 443.99 / 39.78 | 25.00 / 8.34 / 16.67 | 58.33 |

RC55 `boot.img` SHA-256 `669e7075ee310823d31c5ae009b8b6ac27d21ca668068bbe52f1592f85df8a63`，应用仍为 8 ms，三种 SF 合成预算 6→7.5 ms，真机回读一致。RC56 `5d30c8c600c4c29047097121f7d93414c01ac3afbf45ae256dbb1322b880023d` 另启用 [Android 17 GPU 合成背压](https://android.googlesource.com/platform/frameworks/native/+/refs/heads/android17-release/services/surfaceflinger/SurfaceFlinger.cpp)。两版抖音与红果有动态画面及 44100 Hz 双声道活动音轨，红果在 `ShortSeriesActivity` 换集和回看。两版各自系统、桌面、SF 进程未换，崩溃缓冲为空，5200 MHz 载波未新增下降，网关各 4/4，温控服务运行、未覆盖温控状态，电池 Good/Normal。不是听感、断网、原始黑屏片源或长时间稳定性验收。

**01、15 RC54 内存回收候选。** `boot.img` SHA-256 `49941541009e1d3753e0933495b55688a8de525fdc0994ae01bb885ef8cf53a2`。运行内核与构建的 Build ID `b6c27ed608f68cef3f62f8861655e7653dc72660` 一致。[0049](../patches/0049-elish-zram-swap-tables.patch) 仅在 elish、整页交换表、zram0 且表总量不超过 12 MiB 时在启用交换空间前准备表页。此机 4 KiB 页、512 页/簇、6 GiB zram0，对应 3072 张表。全部就绪才保留到 swapoff；部分失败仍用原分配和释放路径。未扩大 zram 或调整回收、OOM、温控策略。提取逻辑检查完整分配、3071 个分配中断位置、超限和非目标机型/设备共 3075 例通过。未在真机强制制造内存耗尽或 swapoff。ADB 就绪时早期内核日志已轮转，无法由日志确认实际准备了几张表。

两次临时引导，均在原密码首次解锁后等待约 5 秒，再核对测试对象 ID 并请求打开同一份 244337 字节 DWG。15:59:27 第 77 秒解锁，启动器 COLD 706 ms，采样约 36 秒，`allocstall_normal + allocstall_movable` 增 241，`pgscan_direct` 增 24509，解锁后最大跳帧日志 41 帧。16:03:08 第 61 秒解锁，COLD 485 ms，采样增量 394、40408，最大跳帧日志 35 帧，SystemUI 最长帧 216.61 ms。启动早期另有 150 帧跳过，不计入解锁窗口。期间未见新的 order-0 告警，未见崩溃，两轮均确认 CAD 画布显示 ORBIT 5172。所列毫秒数为启动器返回，不是图纸完全可编辑时间。仍有直接回收与长帧，不能从这两轮推断稳定性能或排除随机差异。测试图纸已关闭，按哈希删除并确认索引无残留。正常重启即可退出临时内核。

**01、15 RC53 首次解锁内存压力。** 15:48:26 解锁，约 5 秒后请求打开 CAD。开机第 67.232 秒（约 15:48:32）`init` 出现 order-0 分配失败，调用链 `selinux_transaction_write → simple_transaction_get → try_to_free_pages → shrink_folio_list → folio_alloc_swap → cluster_alloc_swap_entry → isolate_lock_cluster → folio_alloc_noprof`。Normal 区空闲 12516 KiB，低于 min 46752 KiB；交换空间尚余 5465468 KiB。15:48:37.510 安全中心跳 768 帧，46.954 SystemUI 跳 372 帧；CAD 启动器 PID 7188 于 38.854 创建、38.906 绑定，50.815 显示，COLD 12052 ms。同期 `start timeout` 的 PID 7020 是 IMS 服务，不是 CAD。内核 OOM 计数 0。该事件证明直接回收时新建交换表失败，不证明是整段卡顿的唯一原因。

**14、18 RC51–53 办公文件。** RC51 用 LibreDWG 0.13.3 自制 3414 字节 DWG，4 条直线、1 个圆、文字 ORBIT 5172。中望 CAD 5.0.5 显示个人版受限和只读，但可以另存。输入圆心和半径后保存的两次独立回读均仅见原圆，未验证键盘精确绘图。触控画圆后点保存，独立解析得到 2 个圆。旧流程保存后文件存在、MediaStore 只剩 `.bak`；人工 `scan_file` 能恢复，另与之前 WPS 保存后大小过期相符。用 [单文件索引脚本](../scripts/ramdisk/elish618_office_index.sh) 手动启动后，触控保存即出现正确的 216529 字节主图并可重开。

RC52 自动服务启动了，但未更新索引。系统 `/proc` 设置 `hidepid=invisible`，模拟服务 UID 2000、附加组 1015 时 `pidof MSLGd` 退出 1，服务状态属性则为 running。RC53 使用 init 状态而不添加 readproc 权限。`boot.img` SHA-256 `561592557aa4930c004c3bd2ebb9ed36b8d7b734fd4255f59aa6cd58ab7fe140`，实际脚本哈希 `41aeb80ba31d710ef269b1c5a249b9ef7b6f50cbcb5004784a506a96de24dd08`。启动 CAD 后系统自动启动监听进程 8629。再次触控画圆并保存，3 秒后查询主图 ID 315、244337 字节，备份 241619 字节，散列与上一次保存的原件相同。关闭后由 ID 315 重开，三处新增圆的 360 个方向各有 312、300、316 个命中轮廓；主机独立解析 4 个圆，半径 20、46.40625、37.125、26.915625。未手动扫描。已核对哈希后移除测试文件及备份，索引无残留。

仅监听主用户下载和文档目录顶层的指定扩展名。未验证二级目录、所有格式或 MTP 主机刷新。CAJViewer 安装目录和工程中未找到原生 CAJ 或 NH 测试文档，已有 PDF 测试不能替代此项。

**14 RC51 OTG 切换时序，未整机引导。** Linux 6.18.32 `drivers/usb/dwc3/core.c` 先退出 gadget，切换角色时可能等 100 ms 再初始化主机；`host.c` 用 `PLATFORM_DEVID_AUTO` 注册 `xhci-hcd`。[原厂 fstab 覆盖](../scripts/ramdisk/elish618_early.sh)的路径匹配 [Android 17 Vold](https://android.googlesource.com/platform/system/vold/+/refs/heads/android17-release/VolumeManager.h) 的 `fnmatch` 规则。旧 [OTG 脚本](../scripts/ramdisk/elish618_otg.sh)只查一次，在两者间隙退出。现在仅当 UDC 和 xHCI 均缺失时每 100 ms 重查，最多 500 ms，切换前复核两者。

在真机 Android shell 替代目录、属性和等待操作，模拟 9 组：旧版漏掉延迟 200 ms 的主机，新版与立即出现一样按 `none → adb` 切换；正常电脑、超时、UDC 回来、MTP、无线调试不写属性；用户切模式或停用调试后不再恢复 ADB。RC50 实机普通 USB 连接时单独运行新脚本立即退出，adbd 5846 未变。RC51 `boot.img` SHA-256 `2c8978a542c4d8400ccd00ed5570025339e3eb196b10179b45ba0efc1d3791cb`，两份 boot 解包后 OTG、Wi-Fi 脚本均与源码一致。未实测实体切换和 Windows 文件传输。

**01、02、13 RC50 连续挂起恢复。** `boot.img` SHA-256 `8199b0076f3335d331023c7fd83e9f86f2a61adfdb7b439e182dfdd9ff10a19b`，运行守护脚本哈希与构建源一致。首次解锁前 15:18:30.690 开始，同样 75 秒定时、睡眠 40258 ms、活动 34746 ms。2 次成功、3 次冻结中止。`IdleMaint` 累计约 20.4 秒，期间只断线一次，15:19:27.691 恢复，网关 5/5。此轮不能验证相邻断线。

第二轮使用临时双定时器，第 22 秒和第 54 秒请求唤醒，中间保持 15 秒活动。实际 55991 ms，活动 24639 ms，睡眠 31352 ms 与统计增量 71610−40258 一致。新增 2 次成功、1 次 `alarmtimer.0.auto` -16，无恢复失败。15:20:55.071 中间唤醒，15:21:01.456 扫描，04.802 关联，10.619 再断开。15:21:27.067 末次唤醒，35.273 再扫描、38.647 关联，40 秒时有路由，5200 MHz 网关 5/5。两次扫描间隔 33.817 秒，确认未再等待上次扫描满一分钟。与 RC49 的唤醒时序不同，不把单次延迟差当成平均提升。未复现 53，仍有深睡断链。全程息屏，wpa_supplicant 3034、系统 2035、SF 1636、桌面 3456 未变。已恢复纯 ADB、移除临时工具，铃声与通知静音。

**13 RC49 连续掉线。** `boot.img` SHA-256 `cc0d97179149398c959e2f27ea86601e24fde83ddb3c5fdece29988be398c850`。实机断网扫描首个间隔 20 秒，移动、静止 PNO 分别为 20000、60000 ms；[AOSP Android 17 资源](https://android.googlesource.com/platform/packages/modules/Wifi/+/refs/heads/android17-release/service/ServiceWifiResources/res/values/config.xml)区分了亮屏断网和息屏 PNO，并不表示此设备有硬件 PNO。RC49 仅将同次掉线后的唯一重试提前到 20 秒，未解决短时间内新掉线被旧时间限制的问题。

15:13:35.755 首次解锁前开始 75 秒定时实验，实际睡眠 50026 ms、活动 24976 ms。成功 3 次，冻结中止 4 次、alarmtimer -16 一次。15:14:04.747 掉线、27.930 系统扫描、31.294 关联；34.500 再掉线。15:14:50.757 定时器返回，直到 15:15:29.280 才再次扫描，32.646 关联，34 秒时有路由，5200 MHz 网关 5/5。两次扫描相隔 61.350 秒。没有关联拒绝记录，不应把第二次等待归因于 53。RC50 在同一息屏内对掉线补扫采用滑动限频：间隔至少 20 秒，第三次与第一次至少相隔 60 秒，同一次掉线最多两次，恢复即取消重试。未新设唤醒闹钟。Android shell 抽取分支模拟 5 组通过。

**01、13 无线恢复边界。** RC48 真机确认 QCA6390 `17cb:1101`、32 个 MSI、原厂 `amss20.bin` 版本 `WLAN.HST.1.0.1.r1-01134-QCAHSTSWPL_SILICONZ-1.521653.4.549581.2`、`bd_k81a.elf`。`iw` 显示 magic packet 唤醒已配置，但 [0016](../patches/0016-elish-fastrpc-and-wifi-suspend.patch) 返回 1 时，cfg80211 仍先执行 `cfg80211_leave_all`，再无 WoW 挂起。[上游讨论](https://lore-kernel.gnuweeb.org/linux-wireless/20261217030538.2426787-1-wei.zhang%40oss.qualcomm.com/raw)的两个提案处理固件崩溃后的接口清理与 IRQ 平衡，验证对象为 QCA6698AQ，未证明能阻止本机 M3 错误。未移除保护、替换固件或注入故障。

**01、02、07 RC48 临时引导。** `boot.img` SHA-256 `7b910ea2bd079dc4c68231d339069758b190c8c559702baaa60c0297615c9413`。真机 `/sys/kernel/notes` 匹配本次 vmlinux Build ID `3b5c1d5cf396183a4ce6e1f2509597bb54c018c7`，BQ27XXX 为内建驱动，双芯汇总模块哈希与构建目录一致。15:04:51 至 15:05:03 每隔 6 秒并发读取两个电芯和汇总节点，共 3 轮：均 present、Good、Normal、99%，3707000+3726000=7433000 µAh，与框架计数相同。首轮内核 4395 mV、30.0°C，框架 4394 mV、29.3°C；15:05:40 两侧均 4390 mV，29.4/29.6°C。未强制刷新。高电量样本不证明真实低电、偶发跳电或长期稳定性。

15:05:40 首次解锁前预检退出 1，15:06:04 原密码解锁进入桌面，CE 可用，原厂认证服务及 keystore2 运行，普通 ADB 预检返回 `ELISH_KEEP_DATA_CHECK_OK`。桌面 3611 绑定组件，SF 1742、系统 2274 未变，崩溃缓冲为空。已恢复锁屏，铃声和通知静音，闹钟 12/15、媒体 1/150。没有刷入、重置凭据或验证不同历史凭据及应用密钥的实际迁移。RC46 压缩包不含 RC47、48 的改动。

**01、02 RC48 电量计健康读数竞态。** [0048](../patches/0048-elish-gauge-health-snapshot.patch) 修复 `bq27xxx` 解锁后检查 FLAGS 再从缓存多次取值的问题。旧版在通过负值检查后若另一轮轮询将字段改成 `-EIO`，健康判断可能将负值截成 `u16` 后误认 FD。现在锁内取一次快照，健康、错误和存在状态依据同一值。没有调整保护位、温控或临界关机分支。提取补丁前后健康函数和实际判断分支，遍历全部 65536 个标志值，稳定输入均无差异；模拟检查后缓存变为 `-EIO`，误报 DEAD 从 32768 降至 0，原有 FD 的 32768 个输入仍报 DEAD。首读错误后更新为有效值仍返回原错误。未在平板上制造总线错误，不证明历史关机由此触发。

**01、02、13 RC47 真机验证。** 14:55:49 临时启动，运行脚本与本地 SHA-256 `f7f170243679cc7c57ad1739c2c189281624eae6a729a468e85b30b49f60dc1e` 相同。锁屏重开 Wi-Fi，14:56:33.386 背光已关、载波 0、PNO 开启，35.615 关联，38.583 时 PNO 已停，5200 MHz 网关 3/3。14:57:35–14:58:52 临时断开 USB 数据，独立时钟 76891−23268=53623 ms 与 SystemSuspend 睡眠总时长一致。2 次成功、2 次冻结阶段被唤醒中止（各约 6 ms，`-16`），设备挂起和恢复失败 0。IRQ 128 为 RTC，不能凭累计计数断定两次中止的具体唤醒源。

同一 `wpa_supplicant` 5510，载波下降次数 2→3。14:58:53 首次回读尚无路由，57.538 系统自动请求扫描，14:59:00.966 重新关联，5200 MHz 网关 5/5。15:03:37 屏幕仍关闭、载波下降计数仍为 3，SF 1656、系统 2083、桌面 3484 未变，崩溃缓冲为空。未亮屏、未手动补扫；深睡仍断链，未覆盖其他 AP。USB 已恢复 adb，临时定时器已移除。

**13 RC47 仅构建，未上机。** 息屏时若尚在关联、随后同一 supplicant 进程才连上，旧分支仅记录载波计数，没有检查 PNO，后续掉线无法进入自动补扫。现统一在息屏首次观测到载波时处理。抽取原分支模拟息屏前已连接、息屏后连接两组，模拟第 13 秒失联后均在第 17、77 秒补扫；支持 PNO 或从未连接两组均未补扫。Android shell 语法与两种 boot 升级档案检查通过，`boot.img` SHA-256 `14aad711d9c573f592b01e0ae15bf126963c967246c3a6e0331a8b75215a5371`。仍需实机验证该时间窗口，未解决深睡主动断链。

**17 RC46 本地测试包。** `dist/elish-OS4.0.6.0.XPYCNXM-6.18.32-v4-rc46-test.tgz`，SHA-256 `105373ce4941470244c83c6ff5b5cc5f15089a071f08fde71144be68a9d73858`。独立流式解压核对 22 个载荷与包内清单逐字节散列一致，整包散列一致。两份 boot 及共用 vendor_boot 与构建目录一致，通过升级档案和第一阶段挂载检查。包含升级、临时引导和回退说明。未刷入或发布，不含此后修改的息屏关联分支。机主休息期间 14:52 实机系统静音，铃声与关联通知均静音，媒体 1/150，闹钟未静音 12/15；不是包内默认值。

**15 RC46 第二次临时引导，竖屏。** 14:46:50 开机完成，媒体外放仍为 1/150。14:47:06 原密码解锁，15 秒后第 64540 ms 开始启动设置，WARM 1461 ms。`MIUIInput` 收到 DOWN 66162、UP 66480 ms（事件时间，10 次移动），`MiuiSettings` 第一个带输入标识的 `DisplayPresentTime` 为 66226.8 ms，距启动约 1687 ms。随后的送显为 66368.5、66401.8 ms，首次拖动仍有 141.7 ms 空隙。相应帧遍历约 124 ms，同时主线程出现连续三次 `onWifiEntriesChanged` 与附近热点条目更新；尚不足以认定为单一原因。启动窗口设置最长 464.36 ms（遍历前 280.07、遍历 129.78），SystemUI 16.56 ms；第 31 秒的导航栏 1261.74 ms 属于开机阶段，不计入切换。稍后连续滚动双向 P95 均 16.67 ms，最大 41.67、25 ms。空闲提示归零，温控未覆盖，5200 MHz 网关 3/3，桌面 3521、系统 2240、SF 1739 未变。首次拖动与稳定后滚动分开记录，15 未勾选。

**08、15 RC46 抖音。** COLD 2290 ms，外放 1/150，活动音轨双声道 44100 Hz、左右增益一致，未听测。一次上滑后中心静止但非黑，复查同方向操作时未见 TextureView 和活动音轨，回滑恢复 1672×941 TextureView 和音轨；不能确定静止内容类型，也不能当作播放通过。两次返回设置 HOT 706、263 ms，最长帧 393.45、137.60 ms。前一次遍历前主线程运行 128.7 ms、排队 70.3 ms，另有 27 个页等待采样，SystemUI 最长 8.12 ms，双向滚动 P95 都为 16.67 ms，最大 41.67、25 ms。崩溃缓冲为空。

**15 RC46 拖动调度。** `boot.img` SHA-256 `17e84d4735bb274ece78eeee75867f17d9c1224ca64a45f5739db6a008811746`。增加 4 个 `0x1087` 拖动条目，超时上限 1500 ms。14:40:34 原密码首次解锁，15 秒后设置 WARM 1239 ms。最长帧 391.13 ms，遍历前 231.22、遍历 125.47、绘制 4.97、同步 0.31、末段 29.17 ms，SystemUI 最长 28.17 ms。左右分栏的左侧列表两次拖动触发 30，持续 871、884 ms 后归零，送显间隔 P95 均 16.67 ms，最大 33.33、25 ms。尚未直接计时首次响应输入。

**08、15 RC46 低音量回归。** 媒体外放从 57/150 降至 1/150，以实际回读为准。红果 COLD 2705 ms，进入 `ShortSeriesActivity`，当前、上滑、下滑回看三组中心像素变化 5.4%–96.4%。切回设置 HOT 366 ms，最长帧 232.02 ms，遍历前主线程运行 105.8 ms、排队 12.9 ms，采到 EROFS、页等待与 Binder。上下滚动送显 P95 均 16.67 ms，最大 25、16.67 ms。未覆盖反馈中的特定剧集。

**15 RC45 惯性滑动对照。** `boot.img` SHA-256 `3260aa3854333eb98c35b0b50966d42362d62e4412f5857a7fee05c4f74cde09`。覆盖各 FPS 惯性滑动条目后共 14 项，14:35:30 首次解锁，约 15 秒后设置 WARM 1235 ms，提示 70390–71472 ms。最长帧 337.04 ms，遍历前 201.32、遍历 77.49、绘制 6.02、同步 0.34、末段 51.87 ms，SystemUI 78.38 ms。拖动仍不触发，P95 16.67/25 ms。

**15 RC44 前台提示。** `boot.img` SHA-256 `5368092b9dd1d1738c28212facf1accd5796866837f831a13df5cddafc5f0aa2`。原厂性能服务针对 4.19 写 `/proc/sys/kernel/sched_boost`，主线无此节点，实机报资源 [3, 0] 失败。同一服务的短时 `0x40CAC000` 请求实测 `cpu.uclamp.min` 0→30→0。仅在内存覆盖已核对的 kona 配置，保留服务控制和超时。14:32:33 原密码解锁，48 秒打开设置，WARM 1266 ms，提示从开机第 69748 至 70902 ms 为 30 后自动归零。最长帧设置 387.91 ms（遍历前 224.42、遍历 102.50）、SystemUI 50.04 ms。只替换 120 Hz 滚动条目时，滑动采样 4.8 秒全为 0，仍报 [3, 0]，上下滚动 P95 16.67/25 ms，未达标。

**08、15、21 RC43 应用与调度对照。** 抖音 COLD 2272 ms。封面网格中心静止，UI 树证实该处为 `cover`，不是播放器。转推荐页后首段、上滑、回看各三对中心采样变化 49.1%–98.3%。红果 COLD 4581 ms，进 `ShortSeriesActivity`，识别第 1、2 集，换集与返回均有动态画面。未覆盖原故障片、手机端设备名称或新扫码。SF、桌面与系统进程未换，崩溃缓冲为空。

红果→设置 WARM 1411 ms，最长帧 332.35 ms，其中遍历前 179.05、遍历 102.62、绘制 13.22、同步 0.44、其后 37.02 ms。抖音与红果热返回分别 355/475 ms，最长帧 218.96/224.75 ms；遍历前采样主线程排队 40.7/45.0 ms，另见 Binder 和页等待。后一次红果热返回 297 ms，最长帧 115.60 ms，Binder 等待指向 system_server 多个线程，不能归因于单一服务。横屏设置左栏 900 ms 双向滚动，临时 top-app `uclamp.min` 0→30→0，反向 P95 33.33→16.67→25.00 ms，超过 17 ms 的间隔 8→3→9，主线程可运行采样在小核的次数 61/66→0/42→57/61。已还原 0，未改温控及核心亲和性。不能把热缓存成绩当作首开验收。

**01、19 RC43 修复指针纹理导致的软重启，实体键盘未验收。** `boot.img` SHA-256 `817255a781c981404da166f8ee7b8e7d5c05ef32fff18c21d92c71ca48dd49be`。仅临时引导，运行中 Turnip 哈希与下述两种 boot 内的新库一致。原密码解锁，日历绑定记录正常。14:09–14:11 使用与 RC42 相同的 uinput 输入程序及系统许可页，Android 识别 `MOUSE | TOUCHPAD`。两次双指滑动，屏幕内容从 Libraries / ANGLE 到 ARM-software 再到 Android，观察到 `Sprite#190` 和 `[BBQ] Sprite#190#191`。再次接入后出现 `Sprite#198`。系统许可页 PID 5960 的 `MIUIInput` 日志：14:10:24.967–25.050 点击 DOWN/UP、moveCount 0，25.886–26.181 按住移动再抬起、moveCount 11。设置搜索框验证 Shift+A 输入大写 A，已移除测试字符和临时程序。
SurfaceFlinger 1683、system_server 1966、桌面 3461 始终未变；crash 缓冲为空，SF 日志没有外部格式拒绝或纹理导入失败。仅验收该崩溃路径与虚拟设备经 Android 到应用的事件，不代表真实蓝牙、长休眠、BOE 或全部软重启已解决。

**01、19 RC42 新复现：触控板指针引发系统软重启。** 14:01:59 在系统许可长列表使用临时 uinput 键盘和多点触控板，Android 识别 `MOUSE | TOUCHPAD` 和 `Touchpad Input Mapper`。双指滑动时，SurfaceFlinger 1735 的 RenderEngine 1802 先报 `Unsupported external DRM format: 875713089`（AR24），再报 Vulkan `-1000072003`、`Sprite`、`54x54 AHB format:5 usage:35123`，最后 `GaneshBackendTexture` 中 SIGABRT。原系统 2243、桌面 3648 随之重建，内核 uptime 连续。区别于 12:33 仅桌面退出，也不是 #1 的 YV12。测试 APK 被安装策略拒绝，未改策略，使用自带许可页。

**RC43 离屏对照。** 同一台平板上，旧驱动按原 usage `0x8933` 分配 32、48、54、72、96、128 方形 BGRA，6 组均为上述 Vulkan 错误。[Mesa 格式转换](https://github.com/chaotic-cx/mesa-mirror/blob/mesa-25.0.3/src/vulkan/runtime/vk_android.c#L380) 缺 HAL BGRA。对固定哈希 v3 驱动[补双向映射](../scripts/packaging/turnip-bgra.mjs)，ARM64 实际函数对比 -512 至 65535 和 YV12，只有 5 ↔ 44 改变。两种启动镜像内新库 SHA-256 `b86410d562bb1ccf54df58486ae67f706d0acb25f06b7da50c95d4c065fccab6`。独立挂载命名空间中复测 6/6 可采样，ANGLE 离屏 54、96 各红蓝 16 点共 64/64 正确；YV12/NV12 36 帧 576/576 正确。主系统仍为旧库哈希，未改 vendor。

**13 RC42 第二轮自动恢复。** 13:52:47–13:57:50 不亮屏，新增 8 次成功挂起，睡眠 286121 ms，独立差值 286120 ms，失败计数不变。13:57:56.091 首扫，59.400 关联拒绝 53；13:58:58.053 自动重试，13:59:03 恢复 5200 MHz，网关 9/9。无人为扫描，仍有约一分钟中断，未验收跨热点与连续联网。更新后的只读保数据预检通过。

**01、02、07、12、13、20 RC42 临时引导。** `boot.img` SHA-256 `fd1b6062f89705896cbe7cb1bc28cc34aafde2307fbc49214a3e45e121da4afc`。板上 `nt36523_ts.ko` 与构建一致，手势待机转扫描 `pid=5961 fw=1a`，可见笔节点、双侧键、插入开关。FPC 仍有 1 枚、HAL 死亡 0。两个电芯与汇总均 Normal，未实测低电。原密码解锁后 13:45:39.732 绑定日历 ID 2，39.807 布局，90 秒监听桌面 3648 未退出。`sys.user.0.ce_available=true` 只表示主用户数据可用，实机 `ro.crypto.state=unsupported`，`ro.crypto.type` 为空，未启用 FBE。

13:47:03–13:52:06 保持线缆供电，临时断开 USB 数据，实际 302110 ms，睡眠 282432 ms、活动 19678 ms。成功挂起 7 次、冻结中止 2 次，无设备挂起或恢复失败。13:52:09.474 首扫，15 秒时息屏有路由，至 27 秒三组网关 9/9，频率 5200 MHz，未触发二次重试。系统进程保持 2243、1735。抽取守护脚本原分支模拟连续短唤醒、断线后 60 秒限频、载波恢复和二次断线，扫描分别在模拟秒 19、79、214，未额外触发。

**07 保数据预检。** 来源检查新增加密状态，六组隔离属性输入中仅 `unsupported`、`unencrypted` 且类型空允许继续。目标检查实际读取 RC42 两份 boot 和 `vendor_boot` 通过，隔离替换解包输出模拟 `/data` 改 ext4、增加 `fileencryption` 或 `metadata_encryption` 均拒绝。未更改设备属性、密钥或分区。临时引导仍沿用 v3 分区，非刷入验证。

**01、02、13 RC39 第二次断开，未通过。** 保持同一息屏窗口，控制台正常挂起，13:37:18–13:42:23 临时断开 USB 数据。定时器经过 302662 ms，活动 17195 ms，实际睡眠 285467 ms 与累计 453074−167607 一致。新增 9 次挂起成功，失败计数不变；桌面、系统进程未换。载波下降 2→3，13:42:27.168 自动补扫，30.220 发起连接，30.499 关联拒绝 53（INVALID_PMKID），13:43:07 仍无载波。13:43:17 人工只执行 `cmd wifi start-scan`，21 秒时恢复路由，网关 3/3，之后确认频率 5200 MHz。没有改动网络或认证配置。RC42 在首次补扫仍未恢复时，间隔至少 60 秒再请求一次，载波恢复取消重试。RC39 真机同时核对两个电芯设计能量各 16600000 µWh，汇总 33200000 µWh。

只读诊断脚本已在 RC39 普通 ADB 下核对桌面 3539 启动和两次绑定记录；空 ID、错误和退出顺序仅用模拟日志检查。更早的 4 小时定时采样有 160 条可读、81 条缺失，包含主动切换多个临时镜像和断 USB 试验，不作为同版本连续稳定时长或实际修复工时。

**02、20 RC40/41 代码与隔离检查。** RC40 仅构建。触控固件看门狗重载前先释放手指、笔尖和侧键；限制压感、距离、倾角到已声明的轴范围。提取 `nvt_pen` 原函数，模拟悬停、异常轴值、双键、ID 帧、释放通过；不是真笔、故障重载或防误触验收。RC41 包含这些改动，`boot.img` SHA-256 `639877c64c99c46b77b90814a372842515d2111af4f8df1e58aae3326ada2f2e`，两种 boot 与 vendor_boot 预检通过。

[0047](../patches/0047-elish-gauge-low-capacity.patch) 对照[原厂位定义](https://github.com/MiCode/Xiaomi_Kernel_OpenSource/blob/52a2f180865f8368828985d6384130acd093fa93/drivers/power/supply/qcom/bq27z561_fg.c#L59)和[低电级别](https://github.com/MiCode/Xiaomi_Kernel_OpenSource/blob/52a2f180865f8368828985d6384130acd093fa93/drivers/power/supply/qcom/bq27z561_fg.c#L1181)，仅补 GL56K251 的 RCA 位 9 预警。用已打补丁的内核函数检查三个共用该分支的型号各 65536 组标志，只有目标型号 8192 组 NORMAL→LOW，未改变任何 CRITICAL、FULL 或百分比计算；未放电或触发真实告警。设计能量另由 `monitored-battery` 提供，`power_supply_sysfs.c` 对 `-EINVAL` 跳过单项，不能由底层无直接实现推断整个通知丢失。

**01、02、07、13 RC39 真实息屏恢复。** 首次解锁覆盖 90 秒 TASKSTATS，未收到桌面退出。13:33:03–13:36:06 USB 数据断开，实际 182139 ms，睡眠 167607 ms、活动 14532 ms，5 次睡眠、1 次冻结中止。13:36:09.884 请求扫描，12.954 发起连接，15 秒时已恢复 5200 MHz，至 36 秒共 5 组网关 15/15。全程未亮屏，载波下降 1→2，桌面 3539、系统 2253、SurfaceFlinger 1745 未变。控制台恢复 Y。说明这次能在恢复 USB 后息屏联网，不说明一直联网或解决半小时失联。

**07、10、12、13 RC39 临时引导。** `boot.img` SHA-256 `72f62a0f73539156028e1ed0877f22394b8ef578f6b0459a6e1871fe9cf7528d`。旧方案把厂商缓存当作内核筛选条件，缓存过期时无法访问另一接口。现由 init 加载 `vendor=none`（双接口模式，不代表没有指纹），不写缓存。13:31:11 两节点均为 system 所有，Goodix 0600、FPC `fingerdown_wait` 0200。HAL 识别 FPC，已有 1 枚，死亡 0；L4C 使用计数 1、L10A 0。未伪造错误缓存，未验证原厂 HAL 在错缓存下是否改选，未实测 Goodix、本人按压或录入。原密码解锁后 CE 可用，保数据预检通过，日历 ID 2 先绑定 106 ms；设备 64 位音频 HAL 与候选哈希一致。

RC39 息屏补扫按载波下降计数去重，要求两轮检查间无成功挂起，间隔至少 60 秒。只请求系统普通扫描，不指定接入点、不改自动加入策略。

**01、02、07、13 RC38，补扫后再次断线。** 临时启动 `boot.img` SHA-256 `d4bc840d0f26869f7f5b67c648c8b9682c00f37bb39b00b048fb05b16b6d2622`。原密码、CE 和保数据预检通过。13:24:34.022 桌面 3553 绑定日历 ID 2，34.078 `hostView MISS id=2`，90 秒 TASKSTATS 监听无对应退出。`MISS` 本身不足以判断崩溃；12:33 异常样本是 `id=null`。

13:25:27–13:28:28 USB 数据临时断开，180294 ms 中活动 42638 ms，系统报睡眠 137657 ms，5 次进入、3 次冻结中止。13:26:27.831 启动存储维护，33.662 发起普通扫描，36.746 开始连接，内核确认关联；约 21 秒后再次深睡断开，下降计数 1→3。定时恢复后载波持续为 0 至 13:29:44。最初按名称查询路由表失败，不能据此报告丢包。13:29:55 亮屏后查全部路由表过滤 wlan0，网关 3/3，平均 2.541 ms。RC38 每段息屏仅补扫一次，不能应对二次断开。

**10 音频故障路径，非听测。** 旧 HAL 切换途中失败可能已断开旧通路，却继续用旧 PCM。候选改为丢弃该 PCM，按最新请求在下次写入前重建，不向错误的设备自动回退。32/64 位 NDK 编译通过，平板上独立进程模拟混音器与 PCM，覆盖插拔失败、共享音轨重开、负值写入结果和新会话。未调用真实声卡，不验收耳机或重复外放听测。

**01、02、13 RC37 分段休眠，长休眠失联仍待定位。** 13:12:55.898–13:15:28.174 保持线缆供电、临时断开 USB 数据，定时 150 秒。墙钟 152278 ms 减去活动 21184 ms，得到睡眠 131094 ms，与系统统计一致。7 次尝试中 2 次冻结早期中止，5 次进入睡眠，最长 48.3 秒，均由本次启动的 IRQ 128（`pm8xxx_rtc_alarm`）唤醒。无设备挂起、恢复、I²C15 或 USB 重连错误，13:15:29 重新枚举，进程未换。无线载波下降计数 2→3，恢复 USB 后仍无载波，13:15:55 亮屏，下一秒网关 3/3，平均 7.879 ms。已恢复 `console_suspend=Y`。不等同于半小时失联已解决，也不是持续联网。

第三次唤醒到再次入睡间隔 11.699 秒，其中 13:14:11.262–21.263 `vold` 等待 `PENDING_DISCARD_THRESHOLD`，`MiuiGcImproveImpl` 报 `gc=0s trim=10s`。没有停用存储维护。维护日志 `battery=-1%` 同期 healthd 为 99%、4389 mV，未见实际跳电证据。

**02、13 息屏重开 Wi-Fi，局部改善。** 在同一台 CSOT/FPC、同一 5200 MHz 热点、USB 数据保持连接的条件下，关闭 Wi-Fi 5 秒后重开，未删除任何已保存网络。RC35 13:00:34 重开，框架恢复 PNO，超过 30 秒仍无载波；13:01:07 临时停用 PNO 并请求普通扫描，13:01:11 恢复，网关 3/3。接口编号始终 7，不能用接口编号判断无线服务是否重启。

- RC36 `boot.img` SHA-256 `cfb8de903905d7f628dde650d6e09eaed2ab5e6d1fbec026cea9566dcf7c8a77`。13:05:03 重开后由守护脚本识别无线服务 PID 变化，普通扫描后约 8 秒自动取得路由，网关 3/3。重开后仍有两次硬件扫描失败。
- RC37 `boot.img` SHA-256 `33fb5317b42c44b1510e055305d16fcba762f30e875a95328893c34af25f5711`。以 [属性等待工具](../src/wifi/elish618_wait_wifi.c) 替换息屏 4 秒 sleep，未改变正常超时，实机确认工具阻塞于 futex。13:09:35 重开后一次 PNO 失败、一次跳过，39.485 关联、40.036 网络验证完成。刚出现路由时第一次 ping 报不可达，13:09:55 网关 5/5，平均 11.393 毫秒。不能用路由出现代替应用联网。13:10:23–42 锁屏下亮、灭、再亮、自动熄屏，PNO 标志 false → true → false，载波 1、下降计数 2 未变。未覆盖其他频段、路由器或长休眠。
- 两轮都是主动重启后仅 `fastboot boot`，原密码首次解锁、CE、只读预检通过，桌面组件 ID 2 分别提前 103、26 毫秒绑定，未观察到目标桌面进程退出。RC37 系统进程 1707、2203，桌面 3666，未新增验收勾选。

RC35 `build/v4/rc35/images/boot.img` SHA-256 `b2aa1d5df212a00110882558f29caad607293aad053cb7086388d6bbffdc3173`。12:55 主动重启临时引导，未写启动分区。第一次锁屏读到 `mPnoScanEnabledByFramework=false`，原密码解锁后回到 true，CE 和升级预检通过。12:56:43.956 日历组件绑定 ID 2，43.976 以 ID 2 构建，未见空值。TASKSTATS 监听因本轮 USB 断开提前退出，未将其计为完整窗口；系统退出记录为空，桌面 PID 保持 3486。

12:57:24–12:58:12 RC35 同样的 45 秒定时和第 10 秒闹钟，未用命令手动设置 PNO。系统日志确认跳过一次不支持的硬件 PNO，重试闹钟 0；共 5 次挂起尝试，成功 4 次、冻结阶段中止 1 次，设备挂起、late、恢复失败均 0。实际睡眠 36.875 秒，独立差值 47.481−10.605=36.876 秒。亮屏约 2 秒后取得默认路由，5200 MHz 网关 3/3、平均 2.157 毫秒，PNO 自动恢复 true，再息屏转 false。USB 为 adb，控制台标志已恢复 Y，临时工具已清理。桌面 3486、system_server 2101、SurfaceFlinger 1749 未变。仍发生深睡断链，尚未验证其他 AP、无 USB 供电、长期休眠、关机原因或桌面偶发退出，02、13 保持未验收。

**02、13 待机与 Wi-Fi 关联排查。** RC34 首轮 `12:47:10.881` 硬件 PNO 请求失败，至 `12:47:21.016` 共 6 次失败，5 次 `WifiConnectivityManager Restart Scan` 唤醒闹钟与 5 次 alarmtimer -16 交错，alarmtimer 持锁合计 10.112 秒。符合 [AOSP WifiConnectivityManager](https://android.googlesource.com/platform/packages/modules/Wifi/+/refs/heads/main/service/java/com/android/server/wifi/WifiConnectivityManager.java) 失败后每 2 秒重试、最多 5 次的逻辑。实机 `config_wifi_background_scan_support=true`、`config_wifiSwPnoEnabled=false`。QCA6390 支持 WoW 网络检测，但本版 ath11k 未实现 `sched_scan_start`，[mac80211](https://github.com/torvalds/linux/blob/v6.18/net/mac80211/cfg.c) 在此情况下返回 `-EOPNOTSUPP`。不能凭 `iw` 的 16 个 SSID 限额认定具备该能力。

12:52:16–12:53:05 RC34 暂时用 [WifiShellCommand](https://android.googlesource.com/platform/packages/modules/Wifi/+/refs/heads/main/service/java/com/android/server/wifi/WifiShellCommand.java) 停用这条 PNO 路径，用第 10 秒闹钟制造中途唤醒。系统记录 `Skipping PNO scan`，成功挂起 3 次，失败新增 0，独立时钟差 38.135 秒、SystemSuspend 增量 38.136 秒。亮屏后已恢复 PNO 为 true、控制台标志 Y，5200 MHz 网关 3/3。两轮闹钟不同，不据此推算续航或排除长期故障。RC35 仅在本机 QCA6390 已连接转息屏、PNO 原为开启时暂停，不修改持久设置，亮屏还原。仍有深睡断链，不能作为后台保活验收。

RC34 `build/v4/rc34/images/boot.img` SHA-256 `f9fdb0d0012a17e9a265e369eb365192feb27458acafdd12979511d6938da835`，12:43:36 主动重启，临时引导，仍为原 v3 vendor_boot、super。12:44:58.664 日历绑定 ID 2，58.671 绘制时已取得 ID，原密码解锁、CE、只读预检通过。桌面 3675 观察时未收到退出事件。温控 AIDL v1 返回 24 个温区、24 组阈值、5 个冷却设备，回调注册、拒重、注销和过滤通过。

12:46:59–12:47:47 单独观察。仅在 `ramoops` 为唯一控制台时临时设置 `console_suspend=N`，用 [0046](../patches/0046-elish-suspend-stage-diagnostics.patch) 记录挂起阶段。45 秒唤醒定时器实测经过 46.973 秒，运行 18.583 秒，差值 28.390 秒，与 SystemSuspend 累计值相同。2 次进入 idle_wait 并由 IRQ 128 唤醒；6 次中止含冻结 1 次、alarmtimer -16 共 5 次，late 和恢复错误均为 0。保留临近闹钟的保护。USB 数据自动恢复，`console_suspend` 已还原为 Y，临时工具已清理。没有覆盖上次 30 分钟长测故障，不能据此归功于 RC33 的 USB 改动。

息屏前 5200 MHz，载波下降计数 1→2；USB 恢复后 22 秒时载波仍为 0，12:48:09 首次亮屏后相邻采样 260.07→260.70 秒间载波恢复，之后确认 5200 MHz，网关 3 发 3 收。载波不等于 IP 就绪时间；未证明深睡保活。12:48:42 桌面 3675、system_server 2263、SurfaceFlinger 1748 未变。上述检查不代替总项验收。

12:37:40 主动重启并再次临时启动同一 RC32。解锁前 `getInstalledProvidersForProfile` 返回 `User 0 must be unlocked for widgets to be available`，符合锁定状态，不应放宽权限。12:40:25.484 发出 `USER_UNLOCKED`，25.633 日历绑定 ID 2，25.678 布局获取 ID 2；上轮同一位置是 null。此次没有 `ErrorWidget`，图标 `UnknownDrawableClassException` 仍有，不能将图标告警单独认定为原因。使用临时 TASKSTATS 监听，仅记录目标主进程退出码，先用自建子进程验证 exit=37。观察窗口未捕获桌面退出，至 12:42:42 桌面 3466、system_server 2235、SurfaceFlinger 1727 未变。已清理临时设备端工具。两个样本表现不同，仍需验证组件绑定时序与进程死亡的关系，未打勾。

12:30:25 Mac 检测到目标 Fastboot，elish、A 槽、解锁，`getvar boot-reason` 不支持；不能判断是自行进入还是按键进入。只临时引导 RC32，12:31:15 ADB 恢复。上次 console-ramoops-0 SHA-256 `0edbe499f6b444439e53120ef94e3e10100b94d87d142698313f4bb7d63941f7`，7 次 s2idle 进入、6 次退出，最后一次 454.992421 秒进入，455.020190 秒暂停控制台，此后缺日志；最后 healthd 为 99%、4389 mV、29.3°C。未见正常关机或 panic 标记；控制台挂起后缺失的部分无法据此定性。已清理本次临时闹钟程序。

RC32 第二阶段实读 `/data` 与 `/metadata` 无 `formattable`，三项认证服务 running。两芯 `current_now` 45000 + 47000 = 92000 µA、`current_avg` 25000 − 23000 = 2000 µA。首次解锁前只读预检退出 1，原密码解锁后通过。未替换 vendor_boot，未测充电。

**首次解锁后桌面退出，未解决。** 12:33:25.866 开始解锁动画。12:33:26.692 桌面 `801028602` 构建日历小组件平板布局，紧接 `hostView MISS id=null`、Flutter `Null check operator used on a null value`、`ErrorWidget`。12:33:26.965 桌面 3592 死亡，12:33:27.170 新进程 6443 启动。系统退出原因 UNKNOWN，未见对应 ANR、原生 tombstone 或 crash 缓冲记录；system_server 2255、SurfaceFlinger 1714 未变。空值是待验证线索，不能认定具体组件或退出原因。未清桌面数据、未删除组件。

总项 4/22，仍在 P0 01、02、07；03–06 暂缓。机主于 12:01 将实际修复时间改为 24 小时。08:50:51 起为本轮墙钟区间起点，不能视为连续有效工时。11:37:17 开始的 30 分钟息屏窗口整段排除，即使期间完成了离线修复也不叠加工时。三份原启动分区备份 SHA-256 与此前核对值相同。

RC29-clean，11:37 进入息屏前为 5200 MHz，载波下降计数 1，挂起成功与失败均为 0，SurfaceFlinger 1758、system_server 2117。以 `CLOCK_BOOTTIME_ALARM` 定时 1800 秒，临时将 `sys.usb.config` 从 `adb` 改为 `none`，未修改持久 USB 属性。12:07:17 预计恢复，12:08:59 Mac 仍无目标 USB、ADB 或 Fastboot 枚举。仅能判定 USB 自动恢复未按时完成，不能据此判断平板关机或真实睡眠时长。先保留现场，短按唤醒后核对计时工具、内核挂起统计、系统进程及 USB 状态，再决定是否临时引导。未查明前不再进行长时间断开数据链路的试验。

## RC33 · 2026-12-19（01 息屏恢复排查，未上机）

12:25 目标设备未恢复枚举。取已编译源码卷中的 `dwc3_gadget_soft_connect`、`dwc3_gadget_pullup` 两个函数，替换外围硬件调用后验证 10 条路径，包括复位失败、EP0 失败、启动超时清理、重试、重复连接、断开、运行时恢复；模拟 PM 引用结余 0。未验证真实寄存器、中断或 USB 枚举。打包器预检已分别识别 RC32、RC33 包名并拒绝诊断目录，不再手填 RC 编号，未生成线刷包。

`build/v4/rc33/images/boot.img` SHA-256 `54cc0fcde1d26ac8a6cdab72fbe668359c5eb77a7af14e57854bfc5e45c83018`，免 Root 版本 `4ae3bf86412790950654aa17b962caa098a852f2c69ddbaae24ff842eccb68db`，vendor_boot 与 RC32 相同。完成构建及 `--check-boot`，未刷写。

[0045](../patches/0045-elish-dwc3-reconnect-errors.patch) 针对 [DWC3 gadget](https://github.com/torvalds/linux/blob/master/drivers/usb/dwc3/gadget.c) 的错误路径：EP0 初始化失败时不再继续置 Run/Stop；启动超时时调用已有断开流程撤销端点和连接状态；由运行时电源管理恢复时，不再把仅控制器恢复误报为 pullup 成功。重置、启动、EP0 错误分开计数，仅用合成日志验证筛选。不能据此定位 RC29-clean 失联；需区分定时进程、系统挂起、USB 配置、控制器及主机枚举。恢复后先核对原系统是否重启、采集日志，再以同一主机对比 RC32 和 RC33，不能用临时断开代替物理复插。

## RC30–32 · 2026-12-19（01、02、07 候选，未验收）

RC30、31 为中间构建。RC32 `build/v4/rc32/images/`：`boot.img` SHA-256 `3aeb8cb7806febabdf322184bace30edf5e3f542e297f12d645c81f1daec6768`，`boot_noroot.img` 为 `42ad764811a884210798bd50874e95eeb9fa9c96d4facea7e88b70db49810e01`，`vendor_boot.img` 为 `794447ad49b6a1e1597215ba901f6171bd7292777c20d789df285ad423493d72`。

- [0043](../patches/0043-elish-gauge-current-now.patch)：依据 [MiCode GL56K251](https://github.com/MiCode/Xiaomi_Kernel_OpenSource/blob/52a2f180865f8368828985d6384130acd093fa93/drivers/power/supply/qcom/bq27z561_fg.c#L965) 将 `current_now` 改为 0x0c，原 0x14 数据单列为 `current_avg`。各自按两颗电芯有符号 µA 求和，保留 Linux 正负号，截止判定仍读平均值。先前记录的电量计电流为平均值，不是瞬时电流或 USB 输入电流。不能据此解释全部电量跳变。
- [0044](../patches/0044-elish-gauge-critical-report.patch)：仅在返回 CRITICAL 时限频记录电量计名、同次缓存 SOC、FD 是否复核及错误码，不增加 I²C 访问或改变关机条件。`adb shell -T sh < diagnose-shutdown.sh` 在有上次控制台时按电芯保留末条与上报次数；一次关机可能有多次查询。用自造日志验证双芯区分、复读失败与末条筛选，未制造真实低电事件。
- 依据 [AOSP Temperature](https://android.googlesource.com/platform/hardware/interfaces/+/refs/heads/main/thermal/aidl/android/hardware/thermal/Temperature.aidl) 把无法读取的温区标为 NaN，保留其他有效值和列表顺序。无 trip 的电池温区仍能查询，不再为不可能变化的阈值等级每两秒轮询。未调整任何保护阈值。
- 从候选包 `vendor_a` 核对 QSEECom、Keymaster、Gatekeeper 均不是一次性服务。两种 boot 解包确认保留显式启动顺序、撤销这三项的 `oneshot`，允许 [Android init](https://android.googlesource.com/platform/system/core/+/refs/heads/main/init/service.cpp) 在异常退出后重新拉起。不主动杀认证进程。移除开机覆写锁屏延时、清理天气及相机私有文件的行为，不回填以前被覆盖的设置。
- [第一阶段](https://android.googlesource.com/platform/system/core/+/refs/heads/main/init/first_stage_mount.cpp) 在逻辑分区前挂载 metadata；[第二阶段](https://android.googlesource.com/platform/system/core/+/refs/heads/main/fs_mgr/fs_mgr.cpp) 对带 `formattable` 且判定已擦除或加密中断的分区有格式化路径。RC32 普通启动两阶段都移除 `/metadata`、`/data` 的 `formattable`。对比 RC31，vendor_boot 解包后只有 `first_stage_ramdisk/fstab.qcom` 改变，DTB、Recovery、厂商恢复出厂配置未改。宿主用实际 vendor fstab 核对两处移除和 OTG 路径，清空用的包内 metadata 镜像展开后 `e2fsck 1.47.2 -fn` 退出 0。未刷入 vendor_boot，临时启动不能证明第一阶段已生效。

## RC29 · 2026-12-19（07 原凭据、温区与脚本，未验收）

- 临时引导 RC29 后，使用 shell 自建一枚需原锁屏认证、有效期 300 秒且仅解锁时可用的 TEE 测试密钥。认证过期拒签，原密码解锁后签名验签成功；重新锁屏拒签、解锁后成功。再次通过 `fastboot boot` 临时引导干净卷的 RC29（`boot.img` SHA-256 `eb4080d7b561110aa019d22832ea130bb0a87881564c5431e83ed50097cec876`），首次解锁前升级预检退出 1、测试密钥不可用；11:33 原密码解锁后 CE 可用，同一测试密钥签名验签成功，预检返回完整成功标记。已移除自建测试密钥和测试程序。未迁移旧软件凭据，未验证第三方应用私有密钥或完整分区升级。
- RC29 与干净卷分别通过系统注册的 Thermal AIDL v1 读取 24 个温区、24 组阈值、5 个冷却设备。干净卷 CPU0 52.7°C、GPU 上侧 42.6°C、电池 30.4°C，回调注册、拒重、注销、带类型注册通过。仍是原 vendor_boot，不代表新增板级 ADC、高温动态回调或充电保护验收。
- 线刷入口只做无 USB、无网络的隔离测试。Bash 19 组，Wine 10 的 cmd 正常保留与清空各一组、另 11 组分支检查。缺确认、冲突、重复设备、截断、ADB 非零退出在模拟重启前停止；B 槽及原序列号消失在模拟刷写前停止。ADB、Fastboot、where、findstr 等使用替身，非 Windows 原生驱动或真实刷写结果。Wine 8 存在命令执行条件不一致，未计入通过。

## RC28–29 · 2026-12-19（01、02 电量读取与恢复，未验收）

RC28 只构建。RC29 `build/v4/rc29/images/` 中 `boot.img` SHA-256 `b1043327f451a99e64182318e895fc9fefabb4dd4c14e0fb57c667dd988c6e4b`，`boot_noroot.img` 为 `d68f0f49851f8da3af5b395c5a7c19f547611222efb015fd9abaae277ff12543`，`vendor_boot.img` 为 `c183a74e6482661e143d0dff543c83d0d737a1386efbfe94e36c9d92dd5314aa`。

- 对照 [原厂电量计](https://github.com/MiCode/Xiaomi_Kernel_OpenSource/blob/52a2f180865f8368828985d6384130acd093fa93/drivers/power/supply/qcom/bq27z561_fg.c) 的 `fg_read_rsoc` 和 8 位 regmap，[0041](../patches/0041-elish-gauge-soc-read.patch) 仅把 GL56K251 的 0x2c 改为单字节，保留其他双字节遥测。非零变零及越界读数再采样一次；复核为零或零值复核失败都不回填旧百分比。持锁取同一代 flags 和容量，双电芯权重使用 64 位中间值。十组逻辑边界检查通过，不是实机低电或校准验收。
- 主线 `i2c-qcom-geni.c` 的 NACK 对应 ENXIO，起停异常对应 EPROTO；[0042](../patches/0042-elish-geni-gauge-read-retry.patch) 把这两类读错误纳入已有三次上限。不扩大一秒级超时重试，不改变写入、充电协议或保护。历史 02:58:33 事件中电量、电压、温度和剩余容量同步失效，一分钟后恢复。[Android BatteryMonitor](https://android.googlesource.com/platform/system/core/+/refs/heads/android13-release/healthd/BatteryMonitor.cpp) 读取整数失败可能返回零；没有同时刻的原始错误码，不能断言是某类总线错误，也不能只靠修改百分比寄存器解决。
- [Linux 源码校验和](https://cdn.kernel.org/pub/linux/kernel/v6.x/sha256sums.asc) 与本地 6.18.32 tar.xz 一致。新 Docker 卷从原始源码应用 34 个补丁重建，复用校验过的 MSM 生成头文件。37 个补丁目标、配置、System.map、两份面板 DTB、两种解包后 ramdisk 及 vendor_boot 与增量构建相同。`Image` 不逐字节相同：40 字节差异集中在两处构建时间、GNU build ID 和内置 cpio 的 dev、dev/console、root 时间字段。未把复构版本混入临时引导镜像。

## RC26–27 · 2026-12-19（01 温度上报，未验收）

RC25 视频负载中 Android 报 `Thermal Status: 0`、`HAL Ready: true`，但温度、阈值和冷却设备列表全空。原厂 HIDL 2.0 报 `ThermalHAL not initialized properly`。同时内核 CPU7 上侧 54.6°C、GPU 上侧 47.7°C、视频 51.2°C。旧库中的 `cpu-0-0-usr` 等名称与主线 `cpu0-thermal` 不同；这不证明发生过热关机，也不能把空数据当成正常温度。

- [温度服务](../src/thermal/elish618_thermal.cpp) 使用 [Android Thermal AIDL v1](https://android.googlesource.com/platform/hardware/interfaces/+/refs/heads/main/thermal/aidl/aidl_api/android.hardware.thermal/1/android/hardware/thermal/IThermal.aidl)，只读主线温区、trip 和冷却状态。passive、hot、critical 映射为上报等级，不写阈值，不发布合成的 SHUTDOWN，未标定的机壳温度和热余量保持未知。保留 HIDL、mi_thermald 与内核保护。
- RC26 两种 boot 解包核对可执行权限、init 和有效 VINTF XML。RC25 对照机上用独立进程加载候选实现，Android 17 自带 `IThermal.Stub.asInterface` 读取 24 个温区、24 组阈值和 5 个冷却设备；类型 2 过滤分别为 1、1、3。回调注册、拒绝重复注册、注销和带类型注册通过。没有强制升温或制造降频事件。独立进程未接管系统服务。
- RC27 调整类型过滤，加入 [K81A 热敏电阻 ADC 通道](../src/kernel/arch/arm64/boot/dts/qcom/sm8250-xiaomi-elish-thermal.dtsi)。依据原厂 `stock-dtbo-5640715.dts`，PM8150 0x4d/0x4e、PM8150L 0x4e，均为 100 kΩ 上拉、比例校准、200 μs 稳定时间。两种面板及 ABL 树均有对应配置。临时启动 boot 不替换 vendor_boot，不能据此确认这些新增通道的实测值。

## RC25 · 2026-12-19（01 主动重启和日常负载，未验收）

`build/v4/rc25/images/boot.img` SHA-256 `ff0764115b5cdcac2eee0da0472006a6203c34c50f2e63b0197edcf3e4cae5c2`。[0040](../patches/0040-ath11k-cancel-ssr-during-shutdown.patch) 回移 [上游 ath11k 关机修复](https://github.com/torvalds/linux/commit/8c79aac429b583301f387374ff37c59be671df87)，避免与无线固件恢复并发释放 MHI 资源。这条路径影响已经发起的重启，不能解释最初为何关机。

- 首次临时启动 RC25 后已连入 5200 MHz，主动执行 `reboot bootloader`，再次临时引导 RC25。上次控制台 58.855 秒收到请求，62.288 秒重启，无 panic、Oops 或固件崩溃。没有注入 RDDM 故障。第二次启动后原密码解锁，CE 可用，system_server 2258、SurfaceFlinger 1727。
- 10:16:02–11:15:59，5200 MHz 下每秒向本地网关发送一个 1400 字节负载，含办公、视频、桌面、息屏及再解锁，12 组共 3600 发 3600 收。45 个 RTT 超过 100 ms，最大 307.410 ms，无超过 500 ms 的样本。载波下降计数始终为 1，system_server / SurfaceFlinger PID 未变，崩溃缓冲为空。USB 连接，内核挂起 0 次；不代表真实深睡、漫游或其他 AP。
- 10:17:24 设置 WARM 1314 ms，收到跳 34 帧提示。帧统计存在完成时间早于预期 Vsync 的无效记录，排除后最长 404.42 ms（flag 1，包含 Vsync 延迟 208.3 ms、输入开始至绘制 98.6 ms、发起绘制到完成 83.5 ms）。并非纯 GPU 耗时。没有重读引起 GPU 挂死的调试节点。
- 自制 24 页 PDF 在 PC WPS 翻至末页；从第 5/6 页交界、第 13 页和第 20 页切换设置再返回，画面中的页码一致。CAJViewer 在第 2 页切至设置后，首次按返回没有退出设置，再次返回才恢复第 2 页，未记录应用崩溃。此处仅为系统稳定性负载，不代表原生 CAJ 格式验收。
- CAJViewer 在第 7、14 页切至设置并等待 3.2 秒后返回，页码均正确，最终到达第 24 页。两款应用再次打开均显示 24/24，关闭自建文档后校验文件哈希与占用情况，仅移除测试对象。期间系统进程未更换，内核 OOM 计数 0。
- 亮屏静止 15 秒 GPU 虽显示 670 MHz，runtime active time 未增加，实际已挂起。设置页静止三段 20 秒，CPU4/7 空闲比例约 98%，UFS 活跃比例 40%–68%。临时同时放宽 CPU/UFS 频率下限前后滑动样本分别 120 / 206 帧，最长 12.63 / 65.46 ms，不能单独归因或作为能耗结果。已恢复亮屏原值，息屏又正常降到 CPU 300/710.4/844.8 MHz、UFS 37.5 MHz。

### RC25 视频负载：区分播放器和硬件节点

运行时仅见 `IComponentStore/software`；`disabled_419_services.txt` 停用了旧 OMX 和 QTI Codec2，原厂库引用 `/dev/video32`、`/dev/video33`，而主线探测为 14 和 15。仅改节点名不能解决厂商控制接口、缓冲布局和服务注册差异。可参考 [AOSP V4L2 Codec2](https://android.googlesource.com/platform/external/v4l2_codec2/+/refs/heads/main/README.md)。

用 FFmpeg `testsrc2=s=1280x720:r=30:d=3` 生成普通非加密样本，按 AUD 分帧，通过 V4L2 M2M MMAP 在 `/dev/video14` 直接解码。每种均送入 90 帧、得到 90 帧。输出 1280×736，跳过 16 行亮度填充。下列 SHA-256 与 FFmpeg 解码对应可见区域相同，不是播放器、屏幕显示、DRM 或编码验证。

| 输入 | 比对范围 | SHA-256 |
| --- | --- | --- |
| H.264 | NV12 亮度 | `4c4470712c7e897b1fb24cf0db439f38bce206be1dc26c7a3725bf2ddab2a02c` |
| HEVC Main | NV12 亮度与色度 | `2333e5a03b274eb2faf75cbe37d6d437ff1ac6cf6cdd0ffa09a35996e337104c` |
| HEVC Main 10 | P010 亮度与色度 | `c8174fe7523afdb55027115d733901fca3f9253b0e651d8d8b1c115e05a6046e` |

实际系统播放器 `com.miui.mediaviewer`，三段本地无音轨 MP4，均在结束前退出，避免自动播放相册其他内容。H.264 1080p60 的 `c2.android.avc.decoder` 在约 11 分 38 秒送显统计 41818 帧，图层丢弃为 0。完整直方图有一次 200 ms 桶；中后段按时间戳去重的 26619 帧无 PTS 缺口，送显间隔 P95 25.001 ms、最大 33.336 ms，不是稳定每帧 16.67 ms。

两份 HEVC 720p30 样本的首段均与上表像素摘要一致。Main 使用 `c2.android.hevc.decoder`，Main 10 未能从资源管理器确认组件。每段分别抽取 4 对画面，中央亮度均值 127.65–127.88，间隔采样均有超过 2400/42050 像素发生变化，末次送显统计 3257、3254 帧，均未见图层丢弃。Main 起播阶段有 233.33 ms 间隔（对应准备间隔 228.29 ms）。没有使用红果问题片源，不能判定 08 已通过。仅移除按名称和哈希核对过的自制文件。

## RC24 · 2026-12-19（01 恢复期总线复测）

`build/v4/rc24/images/boot.img` SHA-256 `9091dd58dbbb153c4e20ed17de4f34bf81a6ac5eb6257487a1aeef6428cac82f`，已去除临时栈跟踪。[0039](../patches/0039-elish-defer-gauge-reads-across-suspend.patch) 让电量计供电状态通知和轮询共用可冻结队列，不改硬件保护、充电协商或唤醒闹钟。

| 开始（设备时间） | 闹钟 | 内核成功 / 中止 | Android 睡眠增量 | BOOTTIME − MONOTONIC | I²C15 -13 / late 失败 |
| --- | --- | --- | --- | --- | --- |
| 10:06:38 | 90 s | 2 / 6 | 73667 ms | 91416 − 17749 = 73667 ms | 0 / 0 |
| 10:08:55 | 180 s | 5 / 5 | 159475 ms | 182028 − 22554 = 159474 ms | 0 / 0 |

两轮合计冻结中止 2 次、alarmtimer -16 共 9 次；不取消临近的系统闹钟。system_server 2278、SurfaceFlinger 1764 保持，崩溃缓冲为空。两轮进入挂起时均断开网络，亮屏后约 0.5 秒首次读取载波均为 1；第二轮当时尚未取到频率，随后报 5200 MHz，网关 5 发 5 收。不能宣称不断网、无待机耗电或已解决反馈者的自动关机。

## RC23 · 2026-12-19（01 休眠统计和恢复期故障定位）

临时引导诊断版 `build/v4/rc23-diag/images/boot.img`，SHA-256 `e7f0fe8a9f5c21ff794e4185ab2f2d380d35293b7b1ba11824b729703933567b`。标准 RC23 仅构建；诊断版额外在 I²C15 首次 -EACCES 时输出一次调用栈，构建后已反向移除该诊断改动。

- [0038](../patches/0038-elish-android-suspend-stats.patch) 和 [统计接口](../src/kernel/kernel/power/elish_wakeup.h) 用 MONOTONIC 记录开销、BOOTTIME 偏移增量记录睡眠时间。原系统服务进程成功打开两个节点。10:01:17–10:02:49 主机窗口内，内核成功 2 次、中止 6 次、late 失败 0 次；Android 读取报错 0 次，累计 70746 ms，与独立进程的 91869 − 21124 = 70745 ms 相差 1 ms。末次 IRQ 128 对应 `pm8xxx_rtc_alarm`，最后一次睡眠 26.631 秒。首次唤醒后恢复 5200 MHz。
- 两次恢复仍各有一次 GENI -13。实测首个错误来自 `bq27xxx_psy_notify_work_fn → power_supply_is_system_supplied → elish_cp_get_property → i2c_smbus_read_byte_data → geni_i2c_xfer`，I²C15 地址 0x65。并非 0x42 音频开关。通知任务在普通 `events` 队列上早于总线 runtime PM 恢复。不能由这一条总线报错反推此前跳电或关机的根因。

## RC22 · 2026-12-19（01 挂起路径对照）

`build/v4/rc22/images/boot.img` SHA-256 `9c2fb4a544204b350550fab4672466d0d68e624cd34d9fd7d26dea129f06959b`。09:51 主动切换至临时 RC22，原密码解锁，system_server 2098、SurfaceFlinger 1757。与 RC21 相比仅改 [0037](../patches/0037-elish-mhi-suspend-uevent.patch)。

RC21 09:47:57–09:49:27 使用 90 秒唤醒闹钟，在释放 USB 数据锁前另持有 3 秒短锁，隔离拆除 gadget 时的事件。两次均在 late suspend 失败，实际挂起 0 ms。冻结后积压的 uevent 每组按顺序只有 `mhi DISABLE`、`SECONDARY BOOTLOADER`、`MISSION MODE`；收包时间是解冻时间，并非内核发出时间。两条 `EPOLLWAKEUP` 订阅来自 Health HAL 和 batterysecret。参照 [MHI EE 通知变更](https://github.com/torvalds/linux/commit/d5411ed6cabd376468f76584b1fe75235325966c)：ath11k 在 late suspend 调用 `mhi_power_down_keep_dev` 时广播本地 DISABLE，后两条则在恢复阶段产生。候选只在 elish 的 ath11k 正常 s2idle 保留设备时跳过该条 DISABLE 广播，不关闭唤醒源、服务、硬件掉电或出错上报。

该轮 09:48:02 断开，第一次亮屏未恢复，第二次亮屏出现关联拒绝 53（[AOSP 定义 INVALID_PMKID](https://android.googlesource.com/platform/external/wpa_supplicant_8/+/refs/heads/main/src/common/ieee802_11_defs.h)）和认证超时，第三次亮屏恢复 5200 MHz。不能把休眠失败和 Wi-Fi 重连失败当成同一项验收。

09:53:13 相同条件复测，MHI 仅出现恢复的 `SECONDARY BOOTLOADER` 和 `MISSION MODE`，无 `DISABLE`。内核成功挂起 2 次，late 失败 0 次；窗口 BOOTTIME 增加 91904 ms、MONOTONIC 增加 18378 ms，差值 **73526 ms**。仍有 1 次冻结中止和 5 次 alarmtimer -16，不能据此宣称待机完全修复。唤醒后首次亮屏约 0.5 秒内载波恢复至 5200 MHz，系统服务未重启。不是待机耗电测试。

两次恢复均有 `geni_i2c 884000.i2c: error turning SE resources:-13`。另有 8 条 `android.system.suspend-service: failed to read suspend time`，`dumpsys suspend_control_internal` 累计睡眠时间为零。实机服务需要 `/sys/kernel/wakeup_reasons/last_suspend_time` 和 `last_resume_reason`，当前内核均缺失；不能直接采用 Android 的零值。对照 [Android 内核接口](https://android.googlesource.com/kernel/common/+/refs/heads/android16-6.12/kernel/power/wakeup_reason.c) 和 [SystemSuspend 读取逻辑](https://android.googlesource.com/platform/system/hardware/interfaces/+/refs/heads/main/suspend/1.0/default/SystemSuspend.cpp)。

## RC21 · 2026-12-19（01 关机条件核对，未验收）

- `build/v4/rc21/images/boot.img` SHA-256 `4459ab19496642d8d53b70ebc81b439818b266840d6796aa880420f42682c97b`，仅用 `fastboot boot`。`elish_dual_fg.ko` 真机状态 live、与构建哈希相同。09:36 原密码解锁后 CE 可用，设置 WARM 1266 ms，返回桌面并息屏，未见系统服务重启。主机时间与平板日志时间有偏差，按 uptime 区分各次引导。
- [关机摘要](../scripts/diagnose-shutdown.sh) 在 RC21 上免 root 运行，前一次内核控制台先收到 `reboot,bootloader` 请求，约 1.4 秒后才出现 vold 退出失败，不能倒置因果。电量历史还包含 12 月 13 日 12:01 的 SHUTDOWN，最后一次采样为 90%，无法判定是否用户主动操作。
- 09:43:21 息屏，使用 `CLOCK_BOOTTIME_ALARM` 注册恢复定时器后，临时 `sys.usb.config=none` 释放数据唤醒锁，45 秒后自动恢复 `adb`。并未拔掉物理线或改动持久 USB 配置。8 次 s2idle 尝试均失败：冻结阶段 2 次，设备挂起 3 次（alarmtimer 返回 -16），late 阶段 3 次。BOOTTIME 和 MONOTONIC 同增 45005 ms，system_server 1981、SurfaceFlinger 1661 不变。断开 ADB 期间的缺样不当作重启。
- 09:43:22.989 Wi-Fi 本地发起断开（reason=3），息屏未恢复，09:44:27.794 唤醒后自动恢复 5200 MHz；没有手动开关 Wi-Fi。系统挂起失败时无线设备仍执行了掉电和固件重载。09:46 第二次切换只触发一次冻结阶段中止，没有进入 late 阶段。此时未运行任何充电功能测试。
- 本机 09:30 留存的 18 条 `SYSTEM_LAST_KMSG` 均以 `Restarting system with command 'bootloader'` 结束，未发现 `SYSTEM_RESTART` 或 system_server 崩溃、看门狗记录。该范围不含此前 1% 关机，不能从重启目标反推操作人。09:34 为加载 RC21 主动重启，RC19 重启前 uptime 1784 秒，不能合并为同一版连续观测。
- 实机 HIDL Health 2.1 回报 `batteryCapacityLevel=NORMAL`。本机 `/system/framework/services.jar` SHA-256 `30807e80ec96a495b26aa13498abc9929cc4581666beacf33e234ae14532a1ac`，`BatteryService.shouldShutdownLocked` 在等级非 -1 时直接判断是否为 1，`shutdownIfNoPowerLocked` 发起原因 `battery` 的关机请求，和 [AOSP](https://github.com/aosp-mirror/platform_frameworks_base/blob/main/services/core/java/com/android/server/BatteryService.java) 的判据一致。`health=dead` 本身不是关机判据；历史那次没有同步的两块电量计标志，不能确认是误报。
- [0036](../patches/0036-elish-confirm-critical-gauge-flag.patch) 在该电量计的有效非零 SOC、缓存等级 CRITICAL 时，持锁复读一次 FLAGS。只有复读成功且 FD 已撤销才报告 LOW，仍置位、通信失败或 SOC 为零均保留 CRITICAL，不改保护阈值。双电芯汇总即使一边未知或读取失败也保留另一边的 CRITICAL。提取汇总函数检查 36 组输入通过，仅为逻辑验证。未强制放电、注入低电或测试充电。

## RC20 · 2026-12-19（仅构建，非插拔验收）

原厂 K81A 设备树包含 FSA4480 和 USB-C MBHC。RC19 对应总线地址 0x42 未绑定，读取 ID 为 0x88。候选内建 FSA4480，双面板设备树补入 SBU 和音频附件连接，WCD938x 接入 Type-C 插拔事件。`boot.img` SHA-256 `3e0f2691626494c641325341456e914bf66bbf89834bbd070a5fbbf85952bc2c`，`vendor_boot.img` SHA-256 `391507e5db0e2e77b3fd3f2b011b68c44c8e03cc333842303693787267584e50`。未刷入新 vendor_boot，未接耳机。机主随后解除静音要求，RC19 媒体有效音量 57/150、铃声 2/15，未重复扬声器听测。

## RC19 · 2026-12-19（临时引导，兼容档案与 Mac MTP）

`build/v4/rc19/images/boot.img` SHA-256 `4b813f6afa1c45f7ac4a5eb037a8fcbc20c3bcec86de09ddd3c9226ddcc8dbaf`。`dist/elish-OS4.0.6.0.XPYCNXM-6.18.32-v4-rc19-test.tgz` SHA-256 `d7578c9e1156530728103851059f33eac1e346f9d43486485f68dd09d63ca075`，外部校验及独立解包的 21 个有效载荷校验通过，两种 boot、vendor_boot 和 shell 脚本与源文件一致。未执行持久刷写，未发布。

- 07：不再只接受 `--from-v3`。新入口 `--keep-data` 先经 ADB 核对运行中的兼容档案、认证服务、解锁状态及分区布局，再锁定原 USB 设备。旧别名执行相同检查。RC18 未标记基线通过；临时启动 RC19 后实读 `k81a-qti-f2fs-a1`、第 4 代，首次解锁前拒绝，原密码解锁后通过。Android shell 注入不同来源属性的 9 组规则测试和 Docker 内无 USB、无网络的 14 组 Bash 替身测试通过，包含跨代、降级、档案不匹配和提前中止。未实测 v5、Windows 批处理或非原厂旧凭据，不能证明历史应用密钥已迁移。
- 13：实际执行与补扫同一路径的系统扫描，`dumpsys wifiscanner` 新增请求，返回 5180/5200/5745 MHz；不能代替拔线后休眠重连。
- 14：macOS 27.4 / USB High Speed，RC19 `mtp,adb`，VID/PID `2717:ff48`。libusb 读取真实 `MSFT100` 描述符，接口 0 为 MTP（06/01/01，3 端点）、接口 1 为 WINUSB（ff/42/01，2 端点）。这不是 Windows 文件资源管理器实测。
- 14：Mac libmtp 1.1.23 直接传中文文件名，上传后切回 ADB，再启用 MTP、重新枚举并下载。Download 下 134217765 字节上行 4.233 秒（30.24 MiB/s）、下行 3.797 秒（33.71 MiB/s），SHA-256 `69797ed6a3e947c923fe3a35904a1968b3c4262dc22b071204aab6a929ac6eec`。根目录 65537 字节 SHA-256 `76f220ece05bb9dbfbabf9a78f25181c420be7f987763bf50af6524bc4cfe01e`。两组逐字节相同，通过 MTP 删除测试对象并恢复 ADB，媒体音量仍为零。未拔插物理线。初次用 `parent_id=0` 传根目录时 `SEND_OBJECT_INFO` 返回 `0x2009`，零字节传输；改用 [AOSP MTP_PARENT_ROOT](https://android.googlesource.com/platform/frameworks/av/+/refs/heads/main/media/mtp/MtpTypes.h) 的 `0xffffffff` 后成功。参见 [MtpServer](https://android.googlesource.com/platform/frameworks/av/+/refs/heads/main/media/mtp/MtpServer.cpp) 与 [libmtp](https://github.com/libmtp/libmtp/blob/v1.1.23/src/libmtp.c)。

## RC18 · 2026-12-19（临时引导，保数据和启动保护）

`build/v4/rc18/images/boot.img` SHA-256 `ba7e6c65669e4cbf24758deadd4337340c084e8c01e6b9837398010f62980deb`。仅临时引导，没有执行线刷或擦除。原 PIN 解锁，主用户 CE 可用，FPC HAL 死亡 0，系统和媒体保持静音。

- 01：删除 USB 数据连接消失 60 秒后进入 Bootloader 和 SysRq 强制重启的路径。USB 状态不能代表开机失败，改为仅记录。真机开机完成后监测服务已退出。没有把历史低电关机归于这条路径。
- 07：从启动脚本移除 `make_f2fs` 和五处空白抽样判定。RC18 真机核对 `/vendor/etc/fstab.qcom` 的 `/data` 行仅删除 `formattable`，仍挂载 F2FS，OTG 主线设备路径保留。没有修改原厂 `/metadata` 的 first-stage 挂载策略。清空安装另由宿主明确 `--erase-data` 并通过环境检查后使用 `fastboot format:f2fs`。按本机分区容量在电脑临时文件上运行 Platform-Tools 37.0.1 `make_f2fs -S ... -g android` 成功，未在设备执行。参考 [Fastboot fs.cpp](https://android.googlesource.com/platform/system/core/+/refs/heads/main/fastboot/fs.cpp)。
- 07：RC17 通过 shell UID 在 AndroidKeyStore 新建独立随机别名的不可导出 HMAC 测试密钥，RC18 临时引导并解锁后用同一别名对相同测试消息计算结果，与主机内存保存的值一致，两次 `securityLevel=1`（TEE）。只清理本次临时测试项及工具，未枚举密码、应用密钥或其他别名。仅证明原厂认证链在本次 boot 变化后仍可用，不代表旧软件凭据可以迁移，也未覆盖 `super` 升级。

## RC17 · 2026-12-19（临时引导，唤醒补扫候选）

**09 验收通过：YV12、NV12 采样纹理导入导致的 SurfaceFlinger 崩溃。** [Issue #1](https://github.com/Lw5959/xiaomi-elish-linux-6.18/issues/1) 的 abort 指向 `isWriteable:0 format:842094169`。本机 `skiavkthreaded`，运行中 allocator 与构建产物 SHA-256 均为 `8bad41b5784950f91f124ae2ae4b98826cad031589251c54c0b8896309baac34`。修复见 [YV12 行距](../src/graphics/elish618_gralloc.h) 与 [分配器能力判定](../src/graphics/elish618_allocator.c)。

- RC3 由 SurfaceFlinger 同时合成两种格式、三种尺寸，54 个色条采样均正确。RC13、RC16 抖音与红果多轮冷启、切换和回看期间系统进程未重启。
- RC17 在平板实际 ANGLE / Turnip Adreno 650 上交替分配 `0x130` 的 NV12、YV12，覆盖 960×720、960×540、1082×720。CPU 写入交替红蓝帧，逐帧以 `eglCreateImageKHR` 导入、绑定外部纹理、着色器采样，再读回 4×4 像素。36/36 次导入成功，576/576 个点颜色正确，首点红 `(254,0,0)`、蓝 `(0,0,255)`。SurfaceFlinger / system_server PID 1677 / 2024 未变，crash 缓冲为空。该轮是离屏 GPU 回读，不冒充 SurfaceFlinger 合成。
- 不包括应用强制要求 `0x300` YUV 写入目标时的回退、指定故障片源能否播放（08），或其他原因的系统重启（01）。

`build/v4/rc17/images/boot.img` SHA-256 `514668f018aec39179729af480f02a12aa8184f4ea922730d5d922f27b596059`。只执行 `fastboot boot`，未替换 RC14 复测压缩包。正常重启恢复原启动分区，补扫逻辑随临时镜像退出。

- 13：保留 0016 的固件恢复保护。[守护脚本](../scripts/ramdisk/elish618_adb_guardian.sh) 在息屏前有连接、息屏期间载波掉线计数增加、唤醒后约 12 个轮询周期仍未连接且 Wi-Fi 开启时，仅请求一次系统扫描；不强制关联、不操作密码或开关。Android shell 抽取逻辑验证掉线、关闭 Wi-Fi、已恢复、再次息屏、原先无网和计数不变六种条件，只有第一种发出请求。真机确认脚本已入镜像，08:45:29 连入 5200 MHz。`iw dev wlan0 disconnect` 返回 EPERM，载波计数仍为 1，未触发补扫。待实际断开 USB 数据线后长息屏、再次唤醒，核对掉线计数、系统扫描、关联、IP 恢复和应用联网。即使补扫成功也不能证明深睡保活或解决关联拒绝。
- 07、12、15：原 PIN 解锁，FPC HAL 死亡 0。横屏解锁约 15 秒后设置 WARM 1232 ms，最长 391.10 ms（198.92/119.07/73.11 ms）。左栏双向滚动 123 个正间隔，P50/P95/最大 8.33/16.67/33.33 ms。静音进入红果，冷启 2611 ms，约 9 秒后返回设置 HOT 377 ms，最长帧 252.57 ms（85.93/136.73/29.91 ms），设置主线程主缺页计数 5900 → 7697，进程 VmSwap 42644 → 35692 KiB。缺页与布局同时存在，不能把整个卡顿归因于换入，不能与 RC16 WARM 直接比较。SurfaceFlinger/system_server 仍为 1677/2024，crash 缓冲为空。结束回桌面息屏。

## RC16 · 2026-12-19（临时引导，实际捕获休眠断网）

`build/v4/rc16/images/boot.img` SHA-256 `e846907fc746ced0198a6cf8db3c30827ef1845da678afcb24642eb361c40fd6`。原 PIN 解锁，FPC HAL 死亡 0，媒体静音，未进行扬声器听测。双电量计加入只读 SMB5 终止状态判定，启动时 99% 和 0x03 → 0x04 仍显示 Charging，按机主要求暂停充电测试，未验收截止和跳电。

- 13：08:18:52 连接 5200 MHz；08:31:37 断开，最后 RSSI −51 dBm。内核 797.879 s 进入 s2idle，797.940 s 本地 `DEAUTH_LEAVING`，798.773 s 重新初始化 QCA6390 固件。符合 [0016](../patches/0016-elish-fastrpc-and-wifi-suspend.patch) 避免 WoW 恢复卡死而主动断链的路径；此次 `suspend_stats/success=0`，不能称为成功深睡。08:37:57 第一次按键唤醒后关联被拒（53），08:38:00 再次尝试后认证超时。仍能扫描到 5200 MHz，单次主动扫描未立即恢复。08:39:04 第二次唤醒，发起连接至关联 348 ms，未执行 Wi-Fi 开关操作。不能将全部 5 GHz 问题归因于同一机制。
- 08、09、21：重连后抖音冷启 2189 ms，首页换片、回看均有画面变化。红果冷启 2805 ms，进入 `ShortSeriesActivity`，OCR 确认第 1 → 2 → 1 集，每段三帧，中心区域亮度变化超过 12 的点占 39.17%–78.11%。SurfaceFlinger/system_server 仍为 1649/1961，crash 缓冲为空，未见 EGL 导入错误。未覆盖指定故障剧集或新扫码。
- 15：从红果进入设置 WARM 1923 ms，窗口最长帧 668.39 ms（至遍历 350.22 ms，遍历至绘制 312.90 ms，余下 5.27 ms）。左栏连续滚动 53 个正送显间隔，P50/P95/最大 8.34/16.67/25.00 ms。主线程有 414 条 MiuiUtils 日志；323 条蓝牙数据库日志来自后台线程，集中在 28 ms 内，不能据此归因。首开长帧未解决。

## RC15 · 2026-12-19（临时引导，电量计读数排查）

`build/v4/rc15/images/boot.img` SHA-256 `7e3e0a417944c2844522957fafd83d2c5beefa370820d6271f1631b90bd553be`。仅 `fastboot boot`，未更新 RC14 压缩包；正常重启回原启动分区。

- 01、02：[0034](../patches/0034-elish-gauge-read-recovery.patch) 修复双消息 I²C 传输只完成 0 或 1 条时仍解码未初始化缓冲区的问题。GL56K251 遇 I/O 错误、远端应答异常或暂时不可用时最多尝试三次，限速记录寄存器与错误码。FLAGS / SOC 读取失败后下次属性查询重新读，不再沿用五秒错误缓存。真实 0% 原样保留，不回填旧值，不更改 FDC、温控、充电截止条件。抽取已应用的 I²C 函数模拟 8 例通过，不代表已定位 RC14 归零原因。
- 07、12、13、15：原 PIN 解锁，FPC HAL 死亡 0，媒体 0 且系统静音，5200 MHz 已关联。设置竖屏 WARM 1214 ms；最长帧 428.53 ms，至遍历开始 206.94 ms、遍历至绘制 133.90 ms、其余 87.69 ms。未消除首开卡顿。
- 07:38:29 开始对照 `battery_level`、`battery_status` 和内核错误，初始两芯 98/98，4392/4394 mV，系统 7322 mAh。与 RC14 从 58% 起充的条件不同。
- 07:56:38 两芯 99/99，113 mA。08:11:46 已为 0 mA。08:17:14 两芯仍各 99%、0 mA、Good，26.3/26.5°C，TCPM 在线值 1，双泵关闭。PM8150B 的 `0x1006 = 0x45`，低三位 5 为 `TERMINATE_CHARGE`，系统仍为 Charging。对照原厂 [smb5-reg.h](https://github.com/MiCode/Xiaomi_Kernel_OpenSource/blob/52a2f180865f8368828985d6384130acd093fa93/drivers/power/supply/qcom/smb5-reg.h) 和 [smb5-lib.c](https://github.com/MiCode/Xiaomi_Kernel_OpenSource/blob/52a2f180865f8368828985d6384130acd093fa93/drivers/power/supply/qcom/smb5-lib.c)，原厂会结合电量、温度和直充路径判定。为对照高电量截止切至 RC16，RC15 开机约 41 分钟，未见跳零或电量计读错，不足以覆盖 RC14 异常时点。

## RC14 · 2026-12-19（临时引导，本地复测包）

`dist/elish-OS4.0.6.0.XPYCNXM-6.18.32-v4-rc14-test.tgz`，8,817,734,487 字节，SHA-256 `8bc4d0229cb7410c21124a65d2fb0fc0fece1d74fa3f96f90964784b32175394`，附同名 `.sha256`。独立流式解包复核 20 个有效载荷、清单、脚本换行和执行位、两种 boot、统一 vendor_boot 及 super 的哈希。实机只临时启动 `boot.img`（`d3f2834df05818ec103d43d37f7dcaa8992c82e2f3007fba7af7f14b7b700803`），重启可回原启动分区。没有运行线刷、重锁、发布或清空命令。不是稳定版。

- 03：[0033](../patches/0033-elish-usb-charge-events.patch) 修复从充电泵发送 USB 事件时的重复设备名和错误在线位。泵 `online=0` 与 USB `online=1` 可同时成立。改为从 usb 电源节点发送，TCPM 读取失败停止直充但不伪造拔线，事件成功后才更新去重缓存。实际函数模拟覆盖 30 次重复、读取失败、固定 PD 与同功率 PPS 切换、事件失败重试和断线。真机启动后 USB 在线、Android Charging，未覆盖原反馈的插拔条件。
- 07、12、15：原 PIN 首次解锁，FPC HAL 死亡计数为 0，保持静音。竖屏首次进入设置 1382 ms，首帧 472 ms、跳过 38 帧，未消除长帧。测试后回桌面息屏。
- 01–03、05：北京时间 00:39:32 至 03:58:11，电脑 USB 5 V / 1.5 A，息屏每分钟采样。58%（双芯 57/58，4228 mAh，1171 mA，32.8°C）→ 01:39 的 76% → 02:39 的 93% → 03:58 的 99%（99/99，7308 mAh，156 mA，26.1°C）。07:33 另取快照为 98/98、7320 mAh、4377 mV、0 mA，系统仍显示 Charging。事件中未见 100% 或 Full。外电在线且未置满电标志时，0004 的逻辑可在电流为零时上报 Charging；不能据此认定仍有充入电流，不能伪造 100%。
- **02:58:33 实际出现跳电**：`battery_level` 在启动后 8475.512 秒从 `[95,4391,265]` 变 `[0,0,0]`，8535.524 秒回到 `[95,4392,265]`。`chargeCntr` 从 6986000 变 0，状态 Unknown，USB 仍在线，电池仍 present。分钟快照漏报了这 60 秒的 Android 异常，后续须查事件流。多字段同步失效符合遥测异常，不是实际放空的证据；没有同期总线错误码，不能确定是 I²C 故障，也没有观测到此次导致关机。
- 01、13、18：07:33 运行约 6 小时 56 分，system_server / SurfaceFlinger 仍为 2139 / 1667，crash 缓冲为空。5200 MHz、−51 dBm，载波掉线计数保持 1，Wi-Fi 事件只见首次关联。按键唤醒背光 0 → 1701，显示周期 8333333 ns，Wi-Fi 省电 on → off，FPC HAL 死亡 0。USB 唤醒锁在场，不代表拔线深休眠、实体双击、指纹解锁或其他路由器验收。复核三个 A 槽启动分区与 RC5 前备份一致。

## RC13 · 2026-12-19（临时引导）

`build/v4/rc13/images/boot.img` SHA-256 `62f1782fffdd87f51f589781403882d6c3b8aebb287d7a03115a7f9abd687554`。复核 `boot_a`、`vendor_boot_a` 和 `dtbo_a` 与 RC5 前备份一致。未持久刷写。原凭据解锁，FPC HAL 死亡计数 0；媒体静音 0，系统静音，未再播放测试音。

- 06、08、09：竖屏抖音、红果分别冷启动 1664/2668 ms。静音前后切片，画面区域有变化，SurfaceFlinger 与 system_server PID 不变，崩溃缓冲区为空。抖音正常运行中 ALSA 时间戳 107.389 s 对应 uptime 107.46 s，待播 7680 帧，混音估算 47991 Hz，首次采样仍有 3 次时间戳错误计数。不是原反馈者的剧集，不推断所有片源正常。
- 15：首次解锁约 15 秒后进入设置，竖屏 `WARM` 1061 ms，首帧 417 ms，跳 31 帧。从抖音/红果热返回 492/526 ms，长帧 332/360 ms。连续滑动按 `uclamp.min=0 → 35 → 0` 对照，P95 分别 25.00/8.34/8.34 ms，末次恢复原值仍然较快，存在缓存干扰，不持久调整。

## RC10 · 2026-12-18（临时引导）

`build/v4/rc10/images/boot.img` SHA-256 `9bf0c985a6daad0c97c1b9948293dac042ea01d0aa5e769708503b197b9f9895`。仅验证单混音策略，未包含 RC11 的 ALSA 时间戳改动。

- 06、10：主声卡取消独立 `deep_buffer`，保留 A2DP、USB 模块。相同播放器、同一测试视频、同样 288000 帧并发静音轨，写入从 11.384 s 变为 5.872 s（不含排空），AudioFlinger 同一 Mixer 有两条活跃轨，采样估计 47998.9 Hz，平均写入 19.86 ms。AAudio 仍报一次欠载。修复了该组并发轨时长接近翻倍的缺陷，不代表已覆盖实际插拔、PPS 或耳机。
- 11：机主确认扬声器功能正常并要求结束听测，结合 RC4 八路 DSP、校准与保护记录，按机主确认勾选。未做逐颗声学测量，不代表其他批次。已结束播放器、移除临时素材和播放工具。后续只做静音测试，23:55 确认媒体 `Muted: true`、有效音量 0，铃声 `SILENT`，不改变勿扰策略。
- 12、15：FPC 已向系统注册，原录入保留，HAL 死亡计数 0。此轮先测播放器后进入设置，不并入首次解锁 15 秒组。设置 `WARM` 1438 ms，最长 483 ms，左右分栏依次完成，仍有长帧。
- 13、02：23:55:52–次日 00:25:56 同一 5200 MHz 网络，含办公应用与约 9 分钟息屏。网关 1800 发、1800 收，无掉线事件，载波下降计数始终 1。最小/平均/最大往返 1.729/13.836/752.066 ms，不能以零丢包推断无瞬时卡顿。电量 49% → 56%，电池健康 Good，USB 全程供电，`android0` 仍持有唤醒源，不是脱线待机测试。息屏后 Wi-Fi 省电启用，CPU 三簇最低频率回落至 300/710.4/844.8 MHz，GPU 最低 305 MHz。扫描另见 5180、5240、5745 MHz；芯片自管 US，不能覆盖所有地区和 DFS 热点。
- 15：三个办公应用仍驻留时，设置 `HOT` 561 ms，采样窗口内主线程主缺页增加 6127 次，VmSwap 从 68292 降到 44584 KiB，最长帧 479 ms。连续滚动 124 个正送显间隔 P50/P95/P99/最大为 8.33/16.67/33.33/50.00 ms。
- 18（北京时间 12 月 19 日）：仅打开自制测试对象。PC WPS 5.0.5 和 CAJViewer 启动器 5.0.4 均能打开双页 PDF，滑动后正文由 ORBIT 变为 LUNAR。中望 CAD 启动器 5.0.5 打开 R12 DXF，初始视口未识别出正文，执行 `_ZOOM` / `_E` 后画布识别到 4276。PC WPS 编辑本地 DOCX，保存后由 3490 变为 9352 字节，检查文档 XML、关闭后重新打开均发现新增的 LUNAR 标记。MediaStore 初次查询仍为旧大小，重新扫描后更新。测试文件已移除。未验证 CAJ 专用格式、DWG 保存、外设组合和真实双击唤醒，不勾总项。

### RC13 修改与离线验证

- 07：启动脚本不再使用固定分区号或旧清空标记授权格式化，不删除 metadata 下的内容。检查 GPT 分区名、挂载状态并读取两个超级块所在页、首个检查点页、中间和尾部。离线二进制夹具覆盖全零、四处非零、短读和读失败；仅全零样本通过抽样检查。抽样不证明整盘已擦除，不能替代完整备份或旧凭据升级实测。没有执行清空脚本。
- 07、17：Bash 模拟 Fastboot 覆盖正常同源入口、非 A 槽、未解锁、锁状态未知、其他机型和无效参数。后五种均在首次写入前停止。Windows 增加相同设备检查和空镜像检查，未运行 Windows 脚本。
- 12：9 组指纹厂商缓存模拟中，已知短名规范化，其他值传 `vendor=none` 交给原厂 HAL，不写回缓存。未在真机伪造模组。
- 06：RC11/12 未引导。RC13 对 32/64 位 HAL 显式声明 ALSA 协议版本，使用单调时间戳并扣除待播帧。已核对两种启动镜像中的脚本和 HAL。后续按机主要求不再做外放听测。

## RC9 · 2026-12-18（临时引导）

`build/v4/rc9/images/boot.img` SHA-256 `0f67c9a7610179ea08162255e48a8de1e8bfa6f28ac976d359189be480e4c203`。

- 03、05：[0032](../patches/0032-elish-pump-id-and-adc.patch) 按 REG_13 全字节区分 BQ25970、SC8551、SC8551A，按原厂单位换算 VBUS、IBUS，开启结温采样。两颗 SC8551A 在电脑 5 V / 1.5 A 合同下，原报 1.334 / 1.332 V 和 0 / 0°C，修正后 5.0025 / 4.99875 V 和 33.5 / 34.0°C。两颗 present=1、online=0，没有误启直充。未用外置电表校准，不能推断原厂快充实测功率。宿主验证三种电流换算及 11 个控制分支，不计入真机验收。
- 15：恢复 `speed` 后首次解锁打开设置 1279 ms，首帧 428 ms，跳过 43 帧。首帧前 233 ms 主线程实际运行约 140 ms，其中约 130 ms 落在 CPU 4–7，排队约 13 ms，不能归因于一直运行在小核。
- 13：23:38:38 主动关闭 Wi-Fi，23:38:39.082 断开，23:38:42.302 自动关联 5200 MHz。`carrier_down_count` 由 1 变 2，后续使用 2 作基线。
- 13：23:39:02–23:53:03，每分钟采样均为 5200 MHz，计数保持 2，系统进程未更换。为临时引导 RC10 中断监测，未得到整段 30 分钟网关丢包率，不能按零丢包记录。
- 10：23:52 停止视频后，单独外放 468051 帧 48 kHz 中文双声道语音，写入 9.545 秒（素材长 9.751 秒），AAudio 记录 1 次欠载。机主确认听感清晰、不抖。此结论只适用于单路播放，不代表逐颗扬声器或并发混音验收。
- 06、10、11：系统播放器播放自制 720p30 H.264 + AAC 双声道素材，原音轨每 10 秒只有 0.15 秒极轻提示音，不用它验收外放。另行并发播放中文语音，机主能听到“一二三四”但声音抖动；八路 DSP 有响应。媒体使用 `deep_buffer`，AAudio 使用 `primary output`，两条 AudioFlinger 线程各自串行写入同一 `pcmC0D0p`，没有混合样本。并发 288000 帧静音写入用时 11.384 秒，单次写入均值 37.30 / 40.86 ms，主输出估算 24316 Hz。停止第二路后视频写入均值恢复 19.84 ms。该现象仅需并发音轨，未证明是所有充电卡顿的根因。

## RC8 · 2026-12-18（编译策略对照，已撤回）

`build/v4/rc8/images/boot.img` SHA-256 `6b8dd47749c9f98a1d56f9f3da4c4e9657dbb92031fb49a015e23c17624717ea`。与 RC7 同一内核。上次启动保留日志显示两泵 `REG_13=0x51`，对应 SC8551A；旧读数 1334000 / 1332000 µV 与电脑 5 V 电源明显不符。

设置 `speed-profile` 的类镜像已映射；同样采样 2 秒，392 个用户态样本，libart 占比降至 25.77%。但 `WARM` 1117 ms、最长帧 499 ms、跳过 40 帧，初始布局 168 ms。首开总时间改善不等于长帧改善，已用 ART 恢复 `speed` 并复核编译状态，不采用 RC8 策略。

## RC7 · 2026-12-18（临时引导）

`build/v4/rc7/images/boot.img` SHA-256 `b836c548ecf6005c0f29b16faccdd5814af76a7eb61e2644371d11ecf979df5d`。启动前新建的三个 A 槽启动分区备份已与设备逐一校验，没有覆盖旧备份。

- 03、05：对照[小米寄存器表](https://github.com/MiCode/Xiaomi_Kernel_OpenSource/blob/52a2f180865f8368828985d6384130acd093fa93/drivers/power/supply/ti/bq25970_reg.h)和[原厂驱动](https://github.com/MiCode/Xiaomi_Kernel_OpenSource/blob/52a2f180865f8368828985d6384130acd093fa93/drivers/power/supply/ti/bq2597x_charger.c#L1062)，[0031](../patches/0031-elish-dual-pump-guards.patch) 将误读的 TSBAT 0x24 更正为 TDIE 0x26，检查主从泵实时与锁存故障（包括原来漏掉的 bit7）、结温、看门狗和使能写入结果，合同缺失时停止请求直充。未提高保护阈值。控制函数在宿主模拟 11 个正常与故障分支，均符合预期，不代表实际硬件已执行回退。
- 本机 USB 合同 5 V / 1.5 A，非实际输入功率。两泵均 present、online=0、温度原始读数为零，不能验证工作结温。双电芯 45% / 45%，3943 / 3947 mV，电流 643 / 658 mA，系统汇总 1301 mA。未验证 PPS、快充温升、关机充电。仍需核查原驱动 OVP/OCP 寄存器编码及芯片特定 ADC 单位，禁止凭显示瓦数验收。
- 15：同为首次解锁后约 15 秒进入设置，`WARM` 1383 ms，最长 420 ms，跳 32 帧。主线程 `simpleperf` 414 个用户态样本、丢失 0；libart 占 39.61%，libdexfile 占 4.35%，类查找、链接和加载是主要热点之一。`speed` 产物 108192732 字节，无应用镜像；仅对设置通过 ART 编译 `speed-profile`，产生 9953872 字节，含 2.3 MiB `classes.art`。不删除配置或数据。试验回退为 `cmd package compile --primary-dex -m speed -p PRIORITY_BACKGROUND com.android.settings`，模块回退见 RC3。

## RC6 · 2026-12-18（临时引导）

`build/v4/rc6/images/boot.img` SHA-256 `85a69aa2f3122c0c97870d36e3650f9df5cd951ed814b0d48d0284e8b7d6e27a`。旧脚本的 `__elish_off__` 属于[非空事务过滤器](https://github.com/aosp-mirror/platform_frameworks_base/blob/main/core/java/android/view/SurfaceControlRegistry.java#L357)。仅在内存中清空这两个旧占位值，重启后系统服务、设置不再出现开启事务栈调试的日志。不是长帧根因的充分证据。

首次解锁后设置 `WARM` 1215 ms，首帧 385 ms，随后跳 41 帧。主线程每 5 ms 采样，预期 Vsync 到输入处理约 203 ms，其中运行约 133 ms、排队约 11 ms、主缺页 93 次；布局约 123 ms，渲染提交前约 50 ms，含管线创建 35.35 ms。缺页次数不能直接换算成延迟，非运行时间也不能全部归因于 I/O。系统崩溃缓冲区为空，USB 充电、5200 MHz 联网，`boot_a` 哈希未变。

## RC5 · 2026-12-18（临时引导）

23:11 核对真机两个启动脚本 SHA-256 与源码一致。原 PIN 首次解锁约 15 秒后，横屏打开设置，进程已存在，`WARM` 1129 ms。92.24–98.81 秒内直接回收与压缩阻塞计数均为零，内存 full PSI 增加约 4 ms，未见 RC4 同级的 GPU 等待。不是首次停顿已消失的证明。

| 单调时钟（秒） | 第 15 项帧时间线 |
| --- | --- |
| 92.872–93.092 | 左栏预期 Vsync 到处理输入约 219 ms。主线程 92.917 开始右栏 SettingsActivity 的 onCreate，92.948 切到 Wi-Fi Fragment，93.033 onStart，93.090 仍在处理 SettingsFragment。不是 219 ms 全部在等待 CPU。 |
| 93.092–93.229 | 左栏布局遍历 130 ms，绘制到入队约 7 ms。 |
| 93.229–93.296 | 渲染提交前约 65 ms，包含 Skia 报告的 Vulkan 管线缓存命中但创建耗时 36.39 ms；交换缓冲区至帧完成约 1.9 ms。首帧合计 424 ms。 |
| 93.097–93.423 | 下一帧预期 Vsync 为 93.097，左栏与右栏分别于 93.296、93.358 报告绘制完成，93.414 Choreographer 报跳过 38 帧。两帧时间重叠，不能把 424 和 325 ms 相加。 |

左栏两次连续滑动，118 个正送显间隔 P50/P95 为 8.33/16.67 ms。临时清空两个事务调试过滤器后，抖音和红果冷启动 2042/2824 ms，切回设置 361/280 ms，设置窗口最长帧 133/115 ms；各 1.5 秒的 `simpleperf stat` 采样中，设置主线程主缺页 298/45 次。SystemUI 与设置均在过滤器调整前已启动，不能用热返回推断首开收益。测试后系统进程未更换，崩溃缓冲区为空，5200 MHz 已连接。

15：旧 USB 看门狗可能在开机时编译 SystemUI，息屏任务又以 SystemUI 单包的 `status=speed` 前缀决定是否跳过整组应用，连 `speed-profile` 都会命中。移除开机编译，息屏后按包请求后台优先级的主 APK 编译，不强制重编；亮屏后不再启动下一包，已开始的一包仍可能运行。已将看门狗纳入 ramdisk 替换清单。两份脚本通过 Android shell 语法检查；对照机设置已是 `speed`，新命令返回 `SKIPPED`，没有重编。此改动不能解释或证明修复 RC4 首次长帧。

`build/v4/rc5/images/` 下 `boot.img`（SHA-256 `2b857dcfb48482201776ffe7de91fb361ec78c820fc69d6dba0831f9df28ece3`）和 `boot_noroot.img`（`46ec770f94275c4e75545b195100234410a02ea9538ef4cf983574783cf2477a`）均已解包比对两个脚本。仅前者临时引导。未刷写，未替换发布包。息屏调度、再亮屏延迟仍待测；临时引导后正常重启恢复原启动分区，不撤销数据分区中的模块或 ART 编译结果。

## RC4 · 2026-12-18（北京时间）

`build/v4/rc4/images/boot.img` 临时引导，SHA-256 `8eac2aaf2529e2c6105b717e4a2a9427df01d1f088b4c3524aaa005caf6bf76b`，未写入启动分区。与 RC3 同时存在声道调整和 LSPosed 启用两处变化，不根据两次启动推断模块对性能的影响。

| 范围 | 观测与边界 |
| --- | --- |
| 07、12、13、22 | 原 PIN 解锁，FPC HAL 死亡计数 0。重连 5200 MHz，息屏省电开启、再亮屏时连接时间连续增长。Magisk 31.1，`lspctl status` 显示 LSPosed 2.2.3 / API 102、`System server: connected`、非安全模式。没有安装应用级插件。 |
| 10、11 | [0030](../patches/0030-elish-speaker-stereo-slots.patch) 保留双声道 48 kHz 输入和八路独立保护，实读四颗左侧 `0x4820=0x100`、四颗右侧 `0x4820=0x001`。分侧播放时左四路、右四路 DSP 温度遥测先后变化。同步播放两种不同频率的双声道测试音 4 秒，AAudio 读 192000 帧，有 1 次欠载；红果正常播放两次采样八路均有变化，保护错误和异常静音为 0。没有逐颗声学测量，不能从 DSP 读数断言八颗喇叭均正常。 |
| 15 | 22:45:05 打开设置，`am start -W` 为 1169 ms，但主界面实际出现 2613 ms 长帧，另一帧 `SwapBuffers` 等待约 2184 ms；设置和 SystemUI 分别跳过 270、363 帧。22:48 冷启动 998 ms，22:51 热启动 217 ms，不代表首次卡顿已解决。列表滚动 118 个正送显间隔 P50/P95 为 8.3/16.7 ms。红果 22:52 冷启动 2967 ms，长帧 1858 ms，其中布局阶段约 1429 ms，主线程等 GC 406 ms。 |
| 09、15 | 诊断干扰：开机后 284.118、303.257、320.838 秒读取 DRM 调试节点 `dri/0/gpu`，284.437、303.405、320.995 秒出现 GPU 故障，随后设置在 `trimMemory` 提交 Vulkan 队列时 `VK_ERROR_DEVICE_LOST` 退出。停止读取此节点，改用帧统计、内核日志和进程状态。该组数据不用于解释 180–183 秒的首次卡顿，也不归因于 LSPosed。 |

### 22:54–23:03 对照

- 15：红果进程冷启 `always → madvise → always` 显示耗时约 2960 / 2690 / 3189 ms（中间值取 ActivityTaskManager 的 Displayed 事件），三轮均有超过 1 秒的界面帧。已恢复 `always`。没有据此更改大页默认值。
- 15：从抖音返回设置，进程未退出，均为热启动。第一次 551 ms，首帧约 410 ms，预期与实际 Vsync 相差 292 ms，交换缓冲区约 1 ms。第二次 310 ms，采样窗口内设置主线程主缺页增加 2049，进程 VmSwap 从 52508 降至 43944 KiB，系统 `pgscan_direct` 未增加。换入是线索，不把整个耗时归给换入，也不等同于首次 2613 ms 长帧。
- 08、11、13：红果热返回 1039 ms，画面中心采样发生变化，音频写入增加 121920 帧，左右各四路 DSP 遥测均变化。剧集视频图层 47 个正送显间隔中位 33.3 ms、P95 50 ms，不能当作界面滚动帧率。5200 MHz 自 22:42:41 连接至 23:03 未见断连事件，载波下降计数保持 1，未覆盖其他热点。
- 22：Magisk 31.1 上启用 Zygisk、安装 LSPosed 并重启至临时 RC4，23:03 再查 `lspd` 在运行、系统服务已连接。抖音冷启动 1673 ms，推荐页切片后返回，三次画面中心亮度均值 0.625 / 0.803 / 0.622；设置、红果切换及正常播放期间（22:58–23:03）崩溃缓冲区无新增记录，SurfaceFlinger 和 system_server PID 不变。此项仅验收上述框架组合与应用共存，不含第三方应用插件、扫码复验或对其他硬件的保证。早先诊断诱发的设置退出见上表。

## RC3 · 2026-12-18（北京时间）

RC2 的本地压缩包不含后续改动，不能作为最终交付。以下记录为临时引导，不是完整升级。

| 范围 | 结果与边界 |
| --- | --- |
| 01、02 | 历史记录 19:49:14 显示 USB、充电、1%、18 mAh、3530 mV、`health=dead`，19:49:22 关机。再次启动为 1%、27 mAh、`health=good`。主线将 FD 标为 CRITICAL，[原厂](https://github.com/MiCode/Xiaomi_Kernel_OpenSource/blob/52a2f180865f8368828985d6384130acd093fa93/drivers/power/supply/qcom/bq27z561_fg.c#L1181) 为 LOW。[Android 17](https://android.googlesource.com/platform/frameworks/base/+/refs/heads/android17-release/services/core/java/com/android/server/BatteryService.java) 优先检查 CRITICAL。缺少当时的两路电芯电压、电流和容量等级，不推定为误关机，不屏蔽临界保护。 |
| 08、09 | 真机 Vulkan 返回 NV12、YV12 可采样但非颜色附件，NV21 导入失败。参照 [ANGLE 校验](https://github.com/google/angle/blob/main/src/libANGLE/renderer/vulkan/android/HardwareBufferImageSiblingVkAndroid.cpp) 修正分配器能力误报。`0x300` YUV 现在不支持而非假装可写。SurfaceFlinger 同时合成 NV12、YV12 各 960×720、960×540、1082×720，54 个色条采样均正确，进程未重启。未证明强制要求 YUV 渲染目标的应用可以回退。 |
| 08、15 | 抖音冷启 1543 ms，换片回看 156 次创建记录，未见 EGL 12300。机主登录[红果免费短剧](https://app.mi.com/details?id=com.phoenix.read) 7.4.9.32 后，《七零满仓过寒冬，我在林场狂炫肉》15 → 14 → 15 集均有画面变化和音频帧增长，未命中原反馈片源。120 Hz 下切集窗口界面帧耗时 P95 达 57–62 ms，存在长帧；含静止及加载时间，不等于解码帧率。 |
| 10、11 | 八路 SPK、Main AMP、DSP1 均 On，保护已加载，48 kHz 双声道运行。左四路 `CSPL_TEMPERATURE` 为 `0x64000`，右四路不同。八路瞬时功率均为 0，不能当作听测。实读 `0x4820` 左四路 `0x101`、右四路 `0x100`，左侧 RX1、RX2 重复槽 1。 |
| 13 | 5200 MHz、80 MHz、HE，连续关联 1624 秒未见断开，网关 180/180，平均 2.56 ms，外网单目标 ICMP 56/75，不能据此认定无线断连。系统 DNS 有两项 BROKEN，抖音域名解析约 0.49–0.82 秒，小米约 0.001–0.017 秒。两站 IPv4/IPv6 TLS 均通，未更改 DNS 或地区。缺反馈热点及跨信道复测。 |
| 22 | 无模块基线为 Magisk 31.1。机主授权后安装[官方 LSPosed v2.2.3](https://github.com/LSPosed/LSPosed/releases/tag/v2.2.3)，核对发布 SHA-256 `1851c6e7a7decdb08620ee51377c2afc7051facfcd9a31d385bc7f8097190d31`，使用官方 `skip_telemetry` 开关，启用内置 Zygisk。模块在数据分区，重启退回旧内核不会自动卸载；可在 Magisk 模块页停用或移除，恢复 Zygisk 关闭并重启。 |

## RC2 · 2026-12-18（北京时间）

本轮用 `fastboot boot` 临时加载 v4，沿用已安装的 v3 `vendor_boot` 和 `super`。已核对 `boot_a`、`vendor_boot_a`、`dtbo_a` 与测试前的 SHA-256 一致。正常重启即回 v3，未验证持久升级或新分区冷启。

- 02–06：读取双电芯，剩余 807 + 861 = 1668 mAh、满充 3668 + 3764 = 7432 mAh；USB 供电期间观测到系统从 23% 升至 36%。关机充电所需的 ODM 标签已编译验证，重打 `super` 稀疏镜像往返一致。不是快充、关机或待机测试。
- 01–03：21:59:21 至 22:03:31 锁屏未反复点亮，未见断充或系统重启。此时 Type-C 为 5 V / 1.5 A 上限，非 PD 快充。主机数据连接 `CONFIGURED` 时 `android0` 持有内核唤醒锁，与 [0022](../patches/0022-usb-configfs-elish-data-wakeup.patch) 相符；挂起成功/失败计数均为 0。**不能据此判断拔线后能否休眠**。
- 07、12：复现指纹节点权限晚于 HAL 启动，服务退出并把缓存重置为 `none`。调整顺序后两次临时启动均自动识别 FPC、原录入保留、HAL 死亡计数 0；原锁屏密码可解锁。未清凭据，未测试本人按压及重新录入。
- 08、09：候选 allocator 上 YV12 960×720、960×540、1082×720、1280×720 和 1920×1080 均可创建 EGLImage 并绑定外部纹理。NV12 `0x130` 可采样；NV12 `0x300` 与 NV21 `0x130` 仍报 EGL 12300。未安装红果，不能代替原剧集复播。
- 08、09、10：抖音 41.5.0 冷启动后播放超过 4 分钟，含连续换片、回看；画面采样有变化，输出为扬声器且写入帧数增长。记录到 166 次 EGLImage 创建，未见 12300，SurfaceFlinger、system_server 和抖音主进程未重启。非八路听测或插拔对比。
- 12、17：一份 `vendor_boot` 配合 ABL 的 `42_02_0a` / `35_02_0b` 分别选 CSOT / BOE 和对应固件。指纹按原厂服务独立探测，驱动互斥供电。已验证 11 个模块签名。四种组合中只有 CSOT + FPC 有真机，CSOT + Goodix、BOE + FPC、BOE + Goodix 及无缓存首次探测均待测。
- 13：候选内核加载签名频规库，多次连接 5200 MHz；不再由脚本强制 CN。芯片自管地区仍为 US，不能推断原反馈热点可用。
- 14：FunctionFS MTP 与 ADB 同时枚举为 `2717:ff48`，macOS 经 MTP 写入再读回 4096 字节测试对象，逐字节一致。已删除该测试对象并恢复仅 ADB。未在 Windows 上验证。
- 18：从桌面启动器分别冷启 WPS、CAJViewer、中望 CAD，确认应用进程及新建/打开、文档菜单、绘图界面；未访问个人文件，未测试保存、再打开。
- 19、20：候选内核通过虚拟复合 HID 输入节点测试；笔侧识别两路霍尔中断、`SW_PEN_INSERTED`、压感、倾角与侧键能力。实体配对、双指滚动、书写与磁吸充电仍缺设备。
- 21：机主确认 21:49 由本人在手机上扫码通过。平板返回推荐流，桌面重开和回收缓存进程后冷启动均进入已登录个人页。手机端设备名称仍待核对。

### 本地交付与回退

- `dist/elish-OS4.0.6.0.XPYCNXM-6.18.32-v4-test.tgz`，8,817,799,113 字节，SHA-256 `3eb6af03180ba0d0ee999b2d805dba609f9df00600ed613b3dc7f1f93aa526a5`。附同名 `.sha256`；仅在本机生成，未提交、未发布。
- 从压缩包逐项读回 20 个文件，与输入和 `SHA256SUMS.txt` 一致。四个 Bash 入口在模拟 Fastboot 下核对机型、启动镜像、保数据及清空分支，缺少确认、混用参数或错误机型均停止。Windows 四入口只核对脚本与 CRLF，未运行。未对设备执行刷写或擦除。
- 仅同源 v3 且确认原厂认证、备份和解锁可用时才考虑升级。临时引导重启即恢复；若已持久升级，不能只切 B 槽或删凭据，需恢复相互匹配的原启动与系统分区。详见[升级与恢复说明](RELEASE.md)。

### 抖音登录与播放不是同一结论

| 时间 | 本机观测 | 判断边界 |
| --- | --- | --- |
| 21:27:44–21:28:04 | 登录页打开，两张截图显示“获取二维码失败 / 点击重试 / 系统繁忙，请稍后再试”。登录页、抖音主进程和系统进程均保留，未见崩溃、ANR 或进程退出。 | 证实这次取码报错，不排除其他时段另有闪退。应用未记录可归因的业务错误码。 |
| 临时引导前后 | 系统 `MediaDrm` 查询曾持续等待不存在的 AIDL Widevine；本机 V816 只有 HIDL 1.3。改用框架原有枚举与回退后，独立 64/32 位能力查询分别由超过 6 秒降至 13/20 ms，未知 UUID 仍返回不支持。 | 修复系统服务发现阻塞，不改变插件、授权和设备身份。不能证明它是扫码报错的唯一原因。 |
| 21:49:03–21:51:49 | 机主本人扫码确认。打开扫码页后 13 秒，系统记录 `wm_finish_activity ... DYLoginActivity,app-request`，返回推荐流；主进程不变。“我”页显示“编辑主页”，返回桌面再打开仍为已登录。 | 这次是登录成功后应用关闭登录页，不是进程崩溃。不能据此判断手机端的设备名称。 |
| 21:54:34 起 | 用 `am kill` 主动回收后台缓存进程，退出原因 `USER REQUESTED`。新进程冷启动 1534 ms，个人页仍为已登录，崩溃缓冲区为空。 | 不是重启平板、退出账号重登或重现所有网络条件。 |

系统和 Android `Build` 均上报 `Xiaomi / M2105K81AC / elish`，设备名为 `Xiaomi Pad 5 Pro`。去掉 Wi-Fi 机型误报的蜂窝能力后曾再次取码失败。`Connect failed` 在正常播放和已登录时也出现，不能推断是登录服务器拒绝。若手机显示未知设备，先不要确认；仅记录出错时间、两端提示及是否退回推荐流，不分享二维码、验证码、账号或完整日志。

## 首轮证据 · 2026-12-18

| 编号 | 已查明 | 未完成 |
| --- | --- | --- |
| 01、02 | 对照机有 `shutdown,battery`；历史统计约 30 小时 23 分钟熄屏耗电 3976 mAh，运行时间与实际时间相同。记录从 42% 到 1% 中间缺失数日，不能当作瞬时跳电。 | 外部关机前日志、脱离 USB 的休眠阻塞源与双电芯放电曲线。 |
| 03、05、06 | v3 会为显示图标切换 PPS，把协议切换当在线变化并强制上报；还将部分功率抬高到 33/67 W。已改为按当前合同能力分级、相同状态去重，并检查两路电芯和充电泵读取结果。 | 对照机仅协商 5 V / 3 A，非实测充电功率。未用反馈者充电头复播或测温升。 |
| 04 | 对照机 pstore 有 `magiskinit: Charger mode or ramdisk is recovery, abort`、读取 `usb/online` 被拒、`battery/temp` 和背光路径缺失。已改首阶段模块清单、背光注册名和 ODM 节点标签。 | 关机接电及转正常启动。 |
| 07、12 | 本机 `ro.boot.fpsensor=fpc`，原厂 Gatekeeper、Keymaster 和指纹服务运行。v3 只提供 FPC 驱动，不具备旧软件密钥迁移能力。 | 反馈设备的模组与升级来源、同源升级后解锁。 |
| 08、09 | v3 Turnip 实际已直读 elish handle。对照机 YV12 的 960×720、960×540、1082×720 原均报 EGL 12300；使用候选布局导入真实 dma-buf，三者创建 EGLImage 和绑定外部纹理均成功。 | 尚未在新包上验证 SurfaceFlinger 与具体剧集。NV12 在 `usage=0x130` 可采样，`0x300` 请求 GPU 写入时仍失败，不能靠改行距解决。 |
| 10、11 | 本机八颗 CS35L41 已绑定，八路 DSP 均选 Protection，校准就绪，耳机检测关闭，默认走扬声器。 | 故障机的路由和各声道实际发声；枚举不能代替听测。 |
| 13 | 对照机扫描到 5200 MHz，Android 强制 CN、无线芯片自管 US、cfg80211 缺签名库。已去掉三处强制覆盖并补齐内核签名频规库。 | 芯片自管地区尚待核实，不能推断全部 5 GHz 信道恢复。 |
| 14 | v3 原厂属性关闭 FunctionFS MTP，内核无 `mtp.gs0`，对照机也无 MTP 端点。已在 boot 事件前启用原厂 FunctionFS 分支。 | 端点绑定、Windows 双向传输及复插。 |
| 16 | [第三方 Recovery 配置](https://github.com/ymdzq/device_xiaomi_elish-TWRP/blob/3d3f10f2fa1eefbeefa8f3072c74320bb625c573/BoardConfig.mk) 使用 recovery-as-boot，boot 标称 128 MiB、对照机为 192 MiB，分区表未列 `mi_ext` 与 `mi_product`。v3 为虚拟 A/B，只有 A 组有 7 个逻辑分区，不能靠切槽恢复。 | [已有镜像](https://github.com/ymdzq/device_xiaomi_elish-TWRP/releases/tag/12930752254) 未验证能正确识别本机、解密/保留数据及处理快照。先临时验证 Recovery，再考虑能核验机型、分区、快照、凭据兼容性和完整回退的更新包；不能把线刷压缩包改名为 ZIP。 |
| 19 | v3 对照机运行蓝牙 HID Host；虚拟蓝牙复合设备识别为键盘、鼠标和触控板。隔离输入节点捕获 Shift+A、左右键、按下移动和双指双槽滑动/抬起。 | 未实测经典蓝牙和 BLE 配对、应用内拖拽/滚动与睡眠重连。 |
| 20 | 对照机识别 STYLUS、压感 0–4095、倾角 ±60° 和双侧键。候选已接两路霍尔变化、吸附收笔、取下与固件恢复后重启扫描。 | 未实测原厂笔、磁吸充电、侧键和掌压，未主动打开反向充电。 |
