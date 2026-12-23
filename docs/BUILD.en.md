# Building and restoring elish

[Project](../README.en.md) · [中文](BUILD.md)

Run the commands from the repository root. Start from the stock-credential K81A v3 package, the current userspace build and both touch firmware files. Keep the signed kernel and matching modules together. The build uses JDK 17 or newer, Android SDK 36, Build Tools 36.0.0, Node.js and the device tree compiler tools.

```bash
PACKAGE_DIR=/path/to/unpacked-v3
export VOLUME_NAME=elish-6.18.32-v4 ELISH_DIST_DIR="$PWD/build/v4/kernel"
export ELISH_QTEE_DIR=build/v4/qtee ELISH_FPC=1
export ELISH_MODULE_SIGNING_KEY=/path/outside/repo/module-signing.pem
bash scripts/build-kernel.sh
bash scripts/build-elish-fpc.sh
bash scripts/build-face.sh
V4_BOOT_DIR=build/v4/local-candidate/images
node scripts/pack-display.mjs "${PACKAGE_DIR:?}/images" "$V4_BOOT_DIR"
```

`ELISH_FPC=1` enables the stock authentication stack for **both** FPC and Goodix. Both boot variants contain the local 2D face service and share one `vendor_boot.img` for CSOT and BOE. Follow the [ODM instructions](BUILD.md#关机充电-odm-与-v4-本地测试包) to rebuild and validate `super.img` before running `go run scripts/packaging/package-v4.go "$PACKAGE_DIR" "${V4_BOOT_DIR:?}" build/v4/images/super.img`. The following legacy template instructions do not create a full v4 package.

### Prerequisites

- **Host**: macOS (Apple Silicon) or Linux (ARM64/x86_64) with Docker, Python 3.10+, `dtc` (`device-tree-compiler`), `adb` / `fastboot`, and **Android NDK r27 / r28+** (with API 35 LLVM toolchain; set `ANDROID_NDK_HOME` if installed in a custom path).
- **Target Device**: Bootloader-unlocked Xiaomi Pad 5 Pro Wi-Fi (`elish` / `M2105K81AC`) running Xiaomi HyperOS 4 (Android 17) with root access on stock kernel for initial backup and firmware extraction.

### Step 1: Extract Stock Backups, Firmware Blobs & System Link Stubs

Proprietary firmware binaries and stock partition images are excluded from Git. Connect your tablet over ADB and run:

```bash
./scripts/extract-device-deps.sh "<YOUR_DEVICE_SERIAL>"
```

### Step 2: Build Userspace HALs & Mainline Linux 6.18.32 Kernel

```bash
# 1. Build 32/64-bit userspace HALs, GLES shim, KeyMint/Gatekeeper, FastRPC & runtime patchers
./scripts/build-userspace.sh

# 2. Build Docker image, fetch Linux 6.18.32 from kernel.org, and compile kernel + modules
./scripts/build-kernel.sh
```

### Step 3: Pack Boot v3 / Vendor Boot v3 / DTBO Images

Legacy development templates only. The v4 installer does not ask users to select a panel.

```bash
export ANDROID_SERIAL="<YOUR_DEVICE_SERIAL>"
export PANEL="csot"   # or boe

python3 scripts/patch-elish-dtb-for-abl.py \
  --in "dist/dtbs/sm8250-xiaomi-elish-${PANEL}.dtb" \
  --out "dist/dtbs/sm8250-xiaomi-elish-${PANEL}-abl.dtb"

python3 scripts/build-dtbo.py --out dist/dtbo-6.18.32-elish.img

python3 scripts/pack-bootimg.py repack-vendor-boot \
  --base "backups/${ANDROID_SERIAL}/vendor_boot_a.img" \
  --dtb "dist/dtbs/sm8250-xiaomi-elish-${PANEL}-abl.dtb" \
  --extra-cmdline "panic=5 loglevel=7 ignore_loglevel clk_ignore_unused pd_ignore_unused androidboot.selinux=permissive" \
  --out "dist/vendor_boot-6.18.32-elish-${PANEL}-drm.img"

python3 scripts/pack-early-adb-boot.py \
  --base "backups/${ANDROID_SERIAL}/boot_a.img" \
  --out build/boot-6.18.32-elish-overlay.img

./scripts/patch-magisk-boot.sh /path/to/Magisk-v31.1.apk \
  build/boot-6.18.32-elish-overlay.img dist/boot-6.18.32-elish.img
```

---

## Flashing and restoring boot partitions

> Back up boot_a, vendor_boot_a and dtbo_a before flashing. Restoring these partitions does not restore super, app data or the previous credentials.

### Temporarily boot v4 on a verified, matching v3 device

```bash
fastboot -s "<YOUR_DEVICE_SERIAL>" boot "${V4_BOOT_DIR:?}/boot.img"
```

Reboot to return to the installed system. Temporary boot does not replace `vendor_boot` or `super`. See the [flashing guide](RELEASE.md) before any persistent upgrade. Run `--keep-data` from the original unlocked Android session with USB debugging authorized. The script checks the data profile, credentials services, partition layout and generation before entering Fastboot. `--erase-data` is destructive and is not a fallback for an incompatible upgrade.

### Restore Stock Linux 4.19 HyperOS 4

```bash
# Option A: Bit-for-bit stock boot_a / vendor_boot_a / dtbo_a restoration
ANDROID_SERIAL="<YOUR_DEVICE_SERIAL>" ./scripts/restore-stock.sh

# Option B: Stock 4.19 kernel with persistent early USB ADB before lockscreen unlock
ANDROID_SERIAL="<YOUR_DEVICE_SERIAL>" ./scripts/restore-stock.sh --early-adb
```
