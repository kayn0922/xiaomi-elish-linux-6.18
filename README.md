# 小米平板 5 Pro 5G · enuma

[English](README.en.md) · [v4 目标](GOAL.md) · [验收清单](TODO.md) · [硬件与截图](docs/HARDWARE.md) · [构建与刷写](docs/BUILD.md) · [线刷说明](docs/RELEASE.md)

本项目将 Linux 6.18.32 和澎湃 OS 4（Android 17，`OS4.0.6.0.XPYCNXM`）适配到小米平板 5 Pro Wi-Fi。**v4 正式版（`elish-OS4.0.6.0.XPYCNXM-6.18.32-release-v4`）** 不要求选择硬件厂商：同一份 `vendor_boot.img` 由内核按 ABL 面板名自动匹配 CSOT / BOE 与对应触控固件，原厂指纹服务独立识别 FPC / Goodix。

## 当前状态（v4 Release，TODO 15/22 已验收，7 项已独立拆出）

- **显示与流畅度**：原生 2560×1600 / 120 Hz，`elish618_composer3` 预排空 `prev_out_fence`、`earlyGl=12.5 ms`、`kawase2` 双滤波模糊并消除息屏重复 `dex2oat`；YV12/NV12 视频黑屏与 `SurfaceFlinger` 崩溃（Issue #1）已根治，抖音/红果连续播放及扫码登录态已核验。
- **电源与充电**：按原厂规格恢复 4.45 V 浮充上限、4.40 V 复充与完整软硬件 JEITA 温控（实机由 97% 充至 100% Full）；修复原装 67W 充电器一插即断连与 PPS 6 s 保活，高电量安全只读上报 `67W Max` 图标。
- **无线、音频与 USB**：5 GHz Wi-Fi 6 中国区频规与 QCA6390 `s2idle` 真 WoW 休眠零断连；蓝牙 A2DP 屏蔽无软件编码器的 `LHDCv2/v3/v5` 空桩并修复 HIDL 15 s 断连定时器（耳机 AAC 持续播放已验）；关闭 USB2 Gadget LPM 并恢复原厂 HS-PHY 眼图调优，Windows 11 480 Mbps 高速 MTP、macOS MTP 与实体 OTG U 盘读写弹出均通过。
- **认证、外设与系统打磨**：原厂 QSEECom / Keymaster / Gatekeeper 与 FPC1540 侧边指纹（保留 FPC/Goodix 互斥）、2D 软件人脸、同源 `--keep-data` 持久保数据升级全流程（原密码解锁、数据与模块无损保留）、蓝牙键盘 `ITouchFeature/default`、双击亮屏、WPS / CAJ / 中望 CAD 办公回归、Magisk 31.1 + ZygiskNext + LSPosed 完整激活均已验证；合入社区 PR #2（官方 Pogo 磁吸键盘 USB2 Host 与 MCU 上电，实刷新版 `vendor_boot.img` 冷启已自动枚举 `3206:3ffc`）与 PR #3（WGP 主动笔 8 倍坐标 `12799×20479` 与小米灵感触控笔 `0022:4d80` 身份识别）；补齐只读 `thermal_message` 节点清零刷屏并消除 `elish618_touch_settings` 开机崩溃。
- **已拆出待后续验证项（7 项）**：BOE 面板与 Goodix 指纹模组实物复核、手写笔侧边 IDT P9418 反向 5V 磁吸无线充守护（独立安全专项）、实体蓝牙触控板睡眠重连、拔线关机充电实测，以及离电整晚长稳追踪，详见 [验收清单](TODO.md)。

**刷写前请备份。** 原厂认证服务无法保证沿用旧软件凭据。保留数据脚本不迁移密钥。当前 SELinux 为 Permissive，用户数据未开启文件加密。临时引导不会更新 ODM 或 vendor。

## 代码入口

| 功能 | 源码和配置 |
| --- | --- |
| 内核与设备树 | [内核覆盖文件](src/kernel/) · [板级设备树](src/kernel/arch/arm64/boot/dts/qcom/) · [补丁](patches/) · [配置](config/) |
| 面板与触控 | [面板驱动](src/kernel/drivers/gpu/drm/panel/) · [触控驱动](src/kernel/drivers/input/touchscreen/nt36523/) · [双击设置](src/touch/) |
| 图层合成与缓冲区 | [Composer3](src/composer3/) · [Allocator、Mapper 和 GLES](src/graphics/) · [GPU 内存统计](src/gpumem_bpf/) |
| 音视频与外设 | [音频](src/audio/) · [蓝牙](src/bluetooth/) · [相机](src/camera/) · [传感器 FastRPC](src/hexagonrpc/) |
| 认证与解锁 | [QTEE、FPC 和 Goodix](src/qtee/) · [软件人脸](src/face/) |
| PC 应用 | [MSLg 挂载和初始化](src/mslg/) |
| 构建与打包 | [内核](scripts/build-kernel.sh) · [用户态](scripts/build-userspace.sh) · [启动镜像打包](scripts/pack-display.mjs) · [组件清单](scripts/packaging/ramdisk.mjs) |
| 启动与刷写 | [init 和启动脚本](scripts/ramdisk/) · [线刷脚本](deploy/fastboot/) |

### 显示和认证服务的来源

系统通过标准 AIDL 接口调用项目的 `elish618_composer3`。启动时同一文件也挂载到高通的服务路径。当前由 SurfaceFlinger 合成图层，Composer3 通过 DRM/KMS 提交画面。详见[显示调用路径](docs/HARDWARE.md#显示服务)。

K81A v4 使用原厂 Gatekeeper 和 Keymaster。仓库保留[软件 Gatekeeper](src/gatekeeper/) 和[软件 KeyMint](src/keymint/) 供旧构建使用。

## 本地文件

`build/` 存放编译中间文件，`dist/` 存放镜像、线刷包和校验和。设备备份放在 `backups/`，原机固件放在 `firmware/`。模块签名密钥保存在仓库外，通过 `ELISH_MODULE_SIGNING_KEY` 指定。

## 许可与上游

原创代码和内核补丁默认采用 [GPL-2.0-only](LICENSE)。第三方组件沿用上游许可，详见 [NOTICE](NOTICE)、[上游来源与贡献者](docs/REFERENCES.md)、[HexagonRPC 许可](src/hexagonrpc/COPYING) 和[人脸组件许可](docs/FACE-LICENSES.txt)。
