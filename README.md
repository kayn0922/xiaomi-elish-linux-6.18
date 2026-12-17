# 小米平板 5 Pro Linux 6.18：elish / enuma

[English](README.en.md) · [硬件与截图](docs/HARDWARE.md) · [构建与刷写](docs/BUILD.md) · [线刷说明](docs/RELEASE.md)

> enuma（小米平板 5 Pro 5G / K81）处于实验性内核构建阶段；仅有 Linux 内核与设备树候选，不是可刷启动包。未经 enuma 真机验证，不要刷写或将其用于 elish。

本项目将 Linux 6.18.32 和澎湃 OS 4（Android 17）适配到小米平板 5 Pro Wi-Fi。实测设备为 K81A、CSOT 面板和 FPC 侧边指纹。BOE 有独立镜像，尚未在真机验证。

## enuma Linux 内核候选

本分支新增 `TARGET=enuma` 专用构建方案和 GitHub Actions 工作流。触发方式：推送到 `enuma-linux-6.18` 分支，或在 GitHub Actions 页面手动运行 `Build enuma Linux 6.18 kernel`。成功后下载 `enuma-linux-6.18.32-unsigned-candidate` artifact。

输出仅包含 Linux `Image`、`Image.gz`、enuma DTB、内核配置、模块归档和 SHA-256 清单。该候选使用公开上游 DTS 与 elish 共用配置作起点，不包含从 enuma 提取的专有固件，也未做真机启动验证；不能称为可刷包。完整用户态适配、设备固件、boot/vendor_boot/DTBO 打包和上机测试仍未完成。

## 当前状态

- 屏幕工作在 2560×1600、120 Hz。机主已验证双击亮屏，应用开关动画仍有长帧。
- 侧边指纹使用原机认证服务。软件 2D 人脸已验证录入和本人解锁，仅供主用户日常使用，不支持 TEE 比对或支付。
- 机主已确认蓝牙音箱播放，以及 OTG U 盘识别、文件读写和安全弹出，写入后复插可正常挂载。WPS、CAJ、中望 CAD 及基础环境的镜像已挂载，文档读写仍需验收。

**刷写前请备份。** 原厂认证服务无法保证沿用旧软件凭据。保留数据脚本不迁移密钥。当前 SELinux 为 Permissive，用户数据未开启文件加密。临时引导不会更新 ODM 或 vendor。

## 代码入口

| 功能 | 源码和配置 |
| --- | --- |
| 内核与设备树 | [内核覆盖文件](src/kernel/) · [板级设备树](src/kernel/arch/arm64/boot/dts/qcom/) · [补丁](patches/) · [配置](config/) |
| 面板与触控 | [面板驱动](src/kernel/drivers/gpu/drm/panel/) · [触控驱动](src/kernel/drivers/input/touchscreen/nt36523/) · [双击设置](src/touch/) |
| 图层合成与缓冲区 | [Composer3](src/composer3/) · [Allocator、Mapper 和 GLES](src/graphics/) · [GPU 内存统计](src/gpumem_bpf/) |
| 音视频与外设 | [音频](src/audio/) · [蓝牙](src/bluetooth/) · [相机](src/camera/) · [传感器 FastRPC](src/hexagonrpc/) |
| 认证与解锁 | [QTEE 和 FPC](src/qtee/) · [软件人脸](src/face/) |
| PC 应用 | [MSLg 挂载和初始化](src/mslg/) |
| 构建与打包 | [内核](scripts/build-kernel.sh) · [用户态](scripts/build-userspace.sh) · [启动镜像打包](scripts/pack-display.mjs) · [组件清单](scripts/packaging/ramdisk.mjs) |
| 启动与刷写 | [init 和启动脚本](scripts/ramdisk/) · [线刷脚本](deploy/fastboot/) |

### 显示和认证服务的来源

系统通过标准 AIDL 接口调用项目的 `elish618_composer3`。启动时同一文件也挂载到高通的服务路径。当前由 SurfaceFlinger 合成图层，Composer3 通过 DRM/KMS 提交画面。详见[显示调用路径](docs/HARDWARE.md#显示服务)。

K81A FPC 版使用原厂 Gatekeeper 和 Keymaster。仓库保留[软件 Gatekeeper](src/gatekeeper/) 和[软件 KeyMint](src/keymint/) 供旧构建使用。

## 本地文件

`build/` 存放编译中间文件，`dist/` 存放镜像、线刷包和校验和。设备备份放在 `backups/`，原机固件放在 `firmware/`。模块签名密钥保存在仓库外，通过 `ELISH_MODULE_SIGNING_KEY` 指定。

## 许可与上游

原创代码和内核补丁默认采用 [GPL-2.0-only](LICENSE)。第三方组件沿用上游许可，详见 [NOTICE](NOTICE)、[上游来源与贡献者](docs/REFERENCES.md)、[HexagonRPC 许可](src/hexagonrpc/COPYING) 和[人脸组件许可](docs/FACE-LICENSES.txt)。
