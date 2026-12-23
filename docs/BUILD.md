# 构建与刷写

[项目首页](../README.md) · [线刷说明](RELEASE.md) · [English](BUILD.en.md)

从仓库根目录执行命令。更新现有 K81A v3 包时，按下文的 v4 增量打包步骤操作。初始 boot 模板与完整线刷包的内容不同，单独替换 boot 不会更新 ODM 或 vendor。

## 1. 环境准备

- **宿主机**：macOS（Apple Silicon）或 Linux ARM64/x86_64，安装 Docker、Python 3.10+、`dtc`（`device-tree-compiler`）、`adb` / `fastboot`，以及 **Android NDK r27 / r28+**（包含 API 35 LLVM 工具链，可通过 `export ANDROID_NDK_HOME=...` 指定）。
- **目标设备**：小米平板 5 Pro Wi-Fi（`elish` / `M2105K81AC`），已解锁 Bootloader，系统为澎湃 OS 4（Android 17）并在原厂内核下具备临时或常驻 root 以提取分区备份与固件。

## 2. 从本人平板提取分区备份、专有微码与系统链接库

本仓库不包含任何受版权保护的高通/联咏专有固件或原厂系统镜像。首次构建前，连接平板并通过 ADB 提取到被 `.gitignore` 忽略的 `backups/`、`firmware/`、`build/` 目录：

```bash
# 若电脑同时连接了多台 Android 设备，请显式传入平板序列号或导出 ANDROID_SERIAL
./scripts/extract-device-deps.sh "<你的平板序列号>"
```

## 3. 编译用户态 HAL 与 Linux 6.18.32 主线内核

```bash
# 1. 编译全部 32/64 位用户态 HAL、GLES 垫片、KeyMint/Gatekeeper、FastRPC 与内存补丁工具
./scripts/build-userspace.sh

# 2. 自动构建 Docker 编译镜像、拉取 kernel.org Linux 6.18.32 源码并在区分大小写卷中编译内核与模块
./scripts/build-kernel.sh
```

内核、QTEE 和 FPC 共用 `elish-6.18.32` 构建卷。复用已有构建卷时，请在运行这三个脚本前将 `VOLUME_NAME` 统一设为该卷的名称。旧版 `0010` 可能覆盖键盘 Makefile，构建脚本会在编译前检查 `gpio_keys.o` 规则，链接后核对 `modules.builtin`。

指定仓库外的 PEM 文件可复用同一把内核模块签名密钥。PEM 需同时包含私钥和 X.509 证书，构建容器以只读方式读取该文件。

```bash
ELISH_MODULE_SIGNING_KEY=/path/to/module-signing.pem ./scripts/build-kernel.sh
```

### 增量构建的输入

FAT32 修复位于 [0025](../patches/0025-fat32-verify-fsinfo-free-hint.patch)。重新构建时应使用包含该补丁的 Image。只替换启动脚本不会更新 FAT32 写回逻辑。

仅重建 QTEE 模块时，在已有对应内核构建卷和 `ELISH_MODULE_SIGNING_KEY` 的环境下执行 `bash scripts/build-elish-qtee.sh`。脚本核对公钥，并用相同的内核 ABI 生成 `dist/qcomtee.ko`。完整内核构建也会生成该模块。

将 v3 原厂凭据线刷包解到独立目录，保留 Magisk 与免 Root 两个 boot，以及底包的 `vendor_boot.img`。打包需要 Node.js 和 `dtc`、`fdtoverlay`、`fdtget`、`fdtput`。打包覆盖层与普通设备树共用 `sm8250-xiaomi-elish-hall.dtsi`、`sm8250-xiaomi-elish-audio.dtsi` 和 `sm8250-xiaomi-elish-gpu.dtsi`。v4 使用一棵中性面板树；内核按 ABL 传入的面板名设置 compatible、触控固件和 PM8009 状态。`ELISH_FPC=1` 是沿用的原厂认证链开关，不指定模组。

内核构建自动校验 `build/wireless-regdb-2026.09.03.tar.xz`，内置 `regulatory.db` 和签名。可选的 `ELISH_MSM_CACHE_VOLUME` 必须指向同版本、已生成 MSM 头文件的旧卷；脚本以只读方式挂载，核对寄存器定义与 Makefile 后复用。它与写入构建结果的 `VOLUME_NAME` 不能是同一个卷。

### 重压缩 system_ext

旧版为容纳 PC 应用使用大块 LZMA。当前使用 Zstandard 和 64 KiB 压缩簇，内核需要 `CONFIG_EROFS_FS_ZIP_ZSTD=y`。以下命令针对从原线刷包提取的 `system_ext_a.img`，在独立构建目录中执行。需要 Go 1.21 以上和支持 LZMA、Zstandard 的 erofs-utils 1.8.6，`REPO` 指向仓库根目录。

```bash
set -eo pipefail
go build -o repack "$REPO/scripts/repack-system-ext.go"
fsck.erofs --extract=source --no-preserve system_ext_a.img
./repack tar system_ext_a.img source | mkfs.erofs -b4096 -zzstd,level=12 -C65536 --workers=6 -T1230768000 -U665eb250-af4a-5dbc-ab56-73db1ad558de --tar=f system_ext.img
./repack verify system_ext_a.img system_ext.img
fsck.erofs --extract=result --no-preserve system_ext.img
diff -qr --no-dereference source result
```

将新镜像和原包的另外六个分区交给 lpmake，保留原 super 大小、分组、只读标志和空 B 槽。新镜像比旧版大，必须按新分区表合成，不能原位覆盖旧偏移。

更新已合入 MSLg 的线刷包时，从待更新的 super 提取 `odm_a.img`，运行 `node scripts/pack-vendor-init.mjs <原 super.img> <odm_a.img> <新 super.img> odm`。该工具只替换 `/etc/init/mslgservice.rc` 的内联内容，保留其大小和所有其他字节。仅适用于本项目未压缩存放该文件的 ODM。存储路径只在初始化时挂载一次，重启 MSLGd 不触碰已有挂载。

处理旧版系统的启动项时，在项目根目录运行 `node scripts/pack-vendor-init.mjs <已解包目录>/images/super.img build/port-os4.0.6.0/elish_base/vendor_a.img build/display/super.img`。输出为新文件，原厂镜像保留。打包工具使用 `lpdump` 和 `dump.erofs` 定位未压缩的内联记录，跳过缺失的 UFS 调试脚本和当前内核未提供的 QSEECom 等待。恢复旧协议服务时需同步恢复该启动动作。

## 4. 打包可刷写的 Boot v3 / Vendor Boot v3 / DTBO 镜像

### 更新 K81A v4 启动镜像

需有原厂 VINTF 清单、两份 K81A 触控固件、已构建的图形和音频组件（含更新后的 `build/graphics/elish618_allocator`），以及一份已解包的 K81A v3 线刷包。`scripts/build-userspace.sh` 还会构建 `build/graphics/elish618_thermal` 和 `build/graphics/elish618_wait_wifi`，两种 boot 均需包含它们并有执行权限。使用 JDK 17 以上、Android SDK 36、Build Tools 36.0.0、Node.js 和 dtc。脚本会下载并核对模型和 Android 库的 SHA-256。依赖许可见 [FACE-LICENSES.txt](FACE-LICENSES.txt)。

```bash
PACKAGE_DIR=/path/to/unpacked-v3
V4_BOOT_DIR=build/v4/local-candidate/images
export VOLUME_NAME=elish-6.18.32-v4 ELISH_DIST_DIR="$PWD/build/v4/kernel"
export ELISH_QTEE_DIR=build/v4/qtee ELISH_FPC=1
export ELISH_MODULE_SIGNING_KEY=/path/outside/repo/module-signing.pem
bash scripts/build-kernel.sh
bash scripts/build-elish-fpc.sh
bash scripts/build-face.sh
node scripts/pack-display.mjs "${PACKAGE_DIR:?}/images" "$V4_BOOT_DIR"
```

输出为 `boot.img`、`boot_noroot.img` 和共用的 `vendor_boot.img`。两种 boot 都包含软件 2D 人脸，原厂指纹、密码和独立触控服务保持启用。检查内核及外置模块使用同一签名证书，不把私钥放入工程或发布目录。不要混用另一个内核的 `ELISH_KERNEL_IMAGE`。

### 关机充电 ODM 与 v4 本地测试包

从上述 v3 `super.img` 提取 `odm_a.img` 至 `build/v4/partitions/`。以下命令保留原 ODM 的 EROFS 元数据和应用运行时，只更新 [关机充电 sysfs 标签](../config/odm_sepolicy.cil)。需 Go 1.21+ 和 erofs-utils 的 LZMA 支持。打包还需要 `bsdtar`（macOS 自带，Debian 对应 `libarchive-tools`）读取启动配置和第一阶段 fstab；若 `/data` 或 `/metadata` 仍允许自动格式化则停止。

```bash
set -eo pipefail
go build -o build/v4/repack scripts/repack-system-ext.go
build/v4/repack odm build/v4/partitions/odm_a.img config/odm_sepolicy.cil | \
  mkfs.erofs --quiet -b4096 -zlzma,level=4 -C262144 --workers=5 -T1230768000 \
  -U27715b1d-1728-4b32-9d9d-34b0b8afc7ee --tar=f build/v4/partitions/odm-v4.img
fsck.erofs build/v4/partitions/odm-v4.img
```

用 `lpdump` 核对底包布局后，在**独立副本**中用新 ODM 替换 `odm_a`，其余六个逻辑分区和空 B 组不变。仅当单段 extent 和镜像大小完全匹配时才可原位替换；否则按原分区表重新合成，不能套用另一份包的偏移。检查 `secilc`、`lpdump`、`img2simg` 与 `simg2img` 往返一致，准备好新的 `build/v4/images/super.img` 后执行：

```bash
go run scripts/packaging/package-v4.go --check-boot "${V4_BOOT_DIR:?指定已核验的启动镜像目录}"
go run scripts/packaging/package-v4.go "$PACKAGE_DIR" "${V4_BOOT_DIR:?指定已核验的启动镜像目录}" build/v4/images/super.img
```

输出 `dist/elish-OS4.0.6.0.XPYCNXM-6.18.32-v4-rc编号-test.tgz` 和终端中的 SHA-256，不刷写、不上传。候选编号取自实际的 `rc编号/images` 目录，例如 `build/v4/rc33/images`，不接受 `rc23-diag` 等诊断目录；同名包或 `.part` 已存在时停止。工具会比较两种实际启动镜像中的代数、数据档案与预检脚本，并核对包名代数。仅从 v3 复用 `dtbo`、`metadata`、两份 vbmeta 和 Magisk 管理器；新启动镜像、新 `super`、[八个入口和只读升级检查](../deploy/fastboot/)、[线刷说明](RELEASE.md) 和许可文件按清单入包。包内 `SHA256SUMS.txt` 按实际字节生成，Windows 脚本为 CRLF，交给平板运行的 `check-upgrade.sh` 和 `diagnose-shutdown.sh` 为 LF。复测与回退见[线刷说明](RELEASE.md)。

发布新代时同步更新 `init.elish618.fpc.rc` 的 `ro.elish618.generation` 与 `check-upgrade.sh` 的 `target_generation`。数据兼容档案独立于版本代数；更换凭据提供方、加密方式或分区布局必须更换档案并评估迁移，不能仅提升代数放行旧数据。对不兼容变更还要撤销无标记旧基线的通路。

当前 `k81a-qti-f2fs-a1` 的来源预检要求 `ro.crypto.state` 为 `unsupported` 或 `unencrypted` 且 `ro.crypto.type` 为空。打包校验读取实际 `vendor_boot` 第一阶段 fstab，要求 `/data` 为 F2FS、`/metadata` 为 ext4，两者均不可带 `formattable`、文件加密或强制加密迁移配置。`inlinecrypt` 是文件系统能力，不能据此判断用户数据已加密。切换档案时要同步评估来源和目标两端检查。

来源还需检查 `vendor.qseecomd`、`elish_keymaster`、`elish_gatekeeper` 的 init PID、`/proc/<pid>/cmdline` 首项和运行状态，不接受已定义的旧软件认证服务。打包时分别核对两份 boot 中的服务声明、启动指令与预检路径。进程启动参数不是密钥来源证明。七个 A 槽分区须按原路径挂载 EROFS，且每个 dm 的唯一底层设备都是物理 `super`。这能拦截额外映射层，不能排除未映射的待处理 OTA；仍须确认无更新待重启或合并。

`pack-display.mjs` 对 v3 两种 boot 内的 Turnip 25.0.3 仅在内存中补齐指针纹理的 BGRA 格式映射，不覆盖底包。驱动 SHA-256 不匹配时停止。更换 Mesa 时应在 `src/vulkan/runtime/vk_android.c` 的 AHB 与 VkFormat 两个转换函数内原生支持 HAL 5 ↔ `VK_FORMAT_B8G8R8A8_UNORM`，不可直接沿用旧偏移或仅替换哈希。除红蓝采样外须验证实际系统指针和 YUV 合成。

### 旧版开发用初始模板（非 v4 线刷入口）

以下仅用于从原厂备份生成旧格式的开发模板，不是 v4 安装步骤。模板中的 `csot` / `boe` 不能替代上一节的运行时识别。

```bash
export ANDROID_SERIAL="<你的平板序列号>"
export PANEL="csot"   # 或 boe

# 1. 生成适配 V816 ABL 的设备树与空操作匹配 DTBO
python3 scripts/patch-elish-dtb-for-abl.py \
  --in "dist/dtbs/sm8250-xiaomi-elish-${PANEL}.dtb" \
  --out "dist/dtbs/sm8250-xiaomi-elish-${PANEL}-abl.dtb"

python3 scripts/build-dtbo.py --out dist/dtbo-6.18.32-elish.img

# 2. 基于原机备份重打包 vendor_boot 与带 overlay.d 内存桥接层的 boot 镜像
python3 scripts/pack-bootimg.py repack-vendor-boot \
  --base "backups/${ANDROID_SERIAL}/vendor_boot_a.img" \
  --dtb "dist/dtbs/sm8250-xiaomi-elish-${PANEL}-abl.dtb" \
  --extra-cmdline "panic=5 loglevel=7 ignore_loglevel clk_ignore_unused pd_ignore_unused androidboot.selinux=permissive" \
  --out "dist/vendor_boot-6.18.32-elish-${PANEL}-drm.img"

python3 scripts/pack-early-adb-boot.py \
  --base "backups/${ANDROID_SERIAL}/boot_a.img" \
  --out build/boot-6.18.32-elish-overlay.img

# 3. 使用与线刷包附带管理器同一份官方 Magisk APK 修补启动镜像
./scripts/patch-magisk-boot.sh /path/to/Magisk-v31.1.apk \
  build/boot-6.18.32-elish-overlay.img dist/boot-6.18.32-elish.img
```

触控 ramdisk 按 elish 的原厂 K81A 设备树选择 `firmware/novatek/novatek_nt36523_k81a_fw01.bin`（CSOT）和 `novatek_nt36523_k81a_fw02_pen.bin`（BOE）。使用原厂内置固件时，按这两个原始文件名保存，以便打包时确认对应面板。

## 5. 为线刷包构建 PC 应用的 ODM

WPS for PC、CAJ 和中望 CAD 共用同版本 HyperOS 的 MSLg `rootfs`、`mslgusrimg` 和原厂辅助脚本。将从原厂镜像提取的 elish ODM 目录保存为 `stock-odm/`。将设备上的 `find /odm -exec ls -ldnZ {} +` 输出保存为 `stock-odm-meta.txt`，以保留文件权限和 SELinux 标签。将 MSLg 资产保存为 `mslg-odm-<ODM 相对路径用连字符连接>`，例如 `mslg-odm-etc-assets-mslgusrimg`。使用含 LZMA 支持的 `erofs-utils` 构建并校验文件系统。

```bash
python3 scripts/build-mslg-odm.py --sources /path/to/odm-sources --out build/odm-with-mslg.img
```

合成线刷包的 `super.img` 时，将生成的镜像作为 `odm_a`。启动后由 `src/mslg/` 内的脚本准备运行时。PC 应用首次打开会解包各自的镜像，挂载成功后启动器继续加载。

---

## 刷写与恢复启动分区

> 先核对原机备份。下面的恢复脚本会写入 A 槽的 boot、vendor_boot 和 dtbo。恢复这三个分区不会还原 super、用户数据或密钥。原厂认证服务和旧软件凭据之间不能直接迁移密码。

### 临时验证 v4（仅限已核实的同源 v3）

```bash
fastboot -s "<你的平板序列号>" boot "${V4_BOOT_DIR:?指定待测启动镜像目录}/boot.img"
```

临时引导不会更新 ODM 或 `vendor_boot`。重启回原系统，不用旧版的 `boot-618-safe.sh` 刷入分厂商镜像。持久升级条件、确认参数与风险见[线刷说明](RELEASE.md)。

### 设置启动与滚动送显测量

仅限已解锁的 elish 原始分辨率、当前启动未进入过系统挂起。准备真实前台，保持方向不变，执行 `node scripts/measure-settings.mjs 设备序列号 home`。首次解锁组约在解锁后 15 秒执行；视频组先确认播放正常，再将 `home` 换成 `douyin` 或 `hongguo`。脚本会打开设置并滑动左栏，不负责解锁、登录或切换媒体音量。

最长帧按窗口列出从 `IntendedVsync` 到 `FrameCompleted` 的各阶段。输入处理前包含错过的垂直同步周期，不能直接等同 CPU 排队；分栏共用帧回调，右栏遍历区间可能含左栏工作；末段包含同步、提交和 GPU 完成等待。需要结合相同单调时钟的调度或日志样本归因。

分别记录启动返回、带输入事件的首次送显、设置及 SystemUI 最长帧、分段送显间隔和实际 MOVE 数。输入依赖本机 MIUIInput 和热返回转场日志；未收到匹配手势、窗口变化或样本不足时不要按通过计算。不同方向、刷新周期和冷热状态应分开比较，注入手势不能替代真实手指测试。

### 从备份恢复原机的三个启动分区

```bash
# 方式 A：逐字节恢复原机备份的 boot_a / vendor_boot_a / dtbo_a
ANDROID_SERIAL="<你的平板序列号>" ./scripts/restore-stock.sh

# 方式 B：恢复原厂 4.19 内核并附带锁屏早期 USB ADB
ANDROID_SERIAL="<你的平板序列号>" ./scripts/restore-stock.sh --early-adb
```
