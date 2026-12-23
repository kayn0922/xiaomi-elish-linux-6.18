# Xiaomi Pad 5 Pro Wi-Fi · elish

[简体中文](README.md) · [Build and restore](docs/BUILD.en.md) · [Screenshots](docs/HARDWARE.md#实机截图) · [Flashing guide (Chinese)](docs/RELEASE.md)

This port runs Linux 6.18.32 and Xiaomi HyperOS 4 (Android 17, `OS4.0.6.0.XPYCNXM`) on the Wi-Fi model. **v4 Release (`elish-OS4.0.6.0.XPYCNXM-6.18.32-release-v4`)** uses one unified `vendor_boot.img` for both displays: the kernel matches CSOT / BOE and touch firmware from the ABL panel ID, while the stock fingerprint service identifies FPC / Goodix independently. `15/22` items in [TODO.md](TODO.md) — including a real persistent `--keep-data` flash from the release archive with original PIN unlock, intact userdata, and live `3206:3ffc` Pogo MCU enumeration — are verified on CSOT + FPC; `7` hardware-gated or long-soak items (BOE panel, Goodix sensor, IDT P9418 stylus wireless TX charging daemon, physical Bluetooth touchpad sleep reconnect, offline charger, and overnight unplugged soak) are tracked separately.

**Back up before flashing.** The stock credential services may reject older software credentials. Keeping userdata does not migrate keys. SELinux is permissive and userdata encryption is disabled.

## Project layout

- [Kernel sources](src/kernel/), [patches](patches/) and [configuration](config/) target the SM8250 platform.
- [Graphics](src/graphics/) contains the allocator, mapper and GLES shim. The project’s [Composer3](src/composer3/) also appears at the Qualcomm service path through an early bind mount. SurfaceFlinger performs client composition. The display runs at 120 Hz, but app transitions still drop frames.
- [QTEE, FPC and Goodix](src/qtee/) use the stock credential services. [Local 2D face unlock](src/face/) is a convenience feature for the owner.
- [Startup scripts](scripts/ramdisk/), the [component list](scripts/packaging/ramdisk.mjs) and the [image packer](scripts/pack-display.mjs) determine which services run.
- Local build files live under `build/` and releases under `dist/`. Keep the signing key outside the repository.

## Hardware support

| Subsystem | Status | Mainline Driver / Userspace HAL Implementation |
| :--- | :---: | :--- |
| **Qualcomm V816 ABL boot** | Normal reboot verified | The port uses Boot Header v3, preserves firmware memory reservations and restores the original reboot mode. Panic recovery is unverified. |
| **11" 2560×1600 120Hz Dual-DSI Display** | CSOT verified, BOE untested | Mainline `drm/msm` DPU1 + `panel-novatek-nt36523` (automatic panel and touch firmware selection) + custom `AIDL IComposer3` |
| **Adreno 650 GPU Vulkan / GLES** | Partial | Mesa 25.0.3 `Turnip` + Android 17 `ANGLE`. YV12 texture imports passed on five sizes. NV12 render targets and NV21 sampling can still fail. |
| **Real-Time Kawase Blur & Lockscreen Blur** | Working | `SkiaVk` Kawase blur + runtime `MiuiSystemUI` patch for crisp lockscreen wallpaper and `backgroundBlurRadius=77` PIN bouncer frosted glass |
| **Touch, Stylus & Pogo Keyboard** | Verified (CSOT + PR #2/#3) | DRM panel follower touch & double-tap wake (`elish618_touch_settings` non-root, zero boot crashes); WGP pen 8x coordinates (`12799×20479`) & Xiaomi Smart Pen ID (`0022:4d80`, PR #3); USB2 host & Pogo MCU power in kernel & `vendor_boot` DTB (PR #2). IDT P9418 magnetic wireless charging TX daemon is tracked separately. |
| **CS35L41 & Bluetooth Audio** | Verified | 8× CS35L41 speakers + WCD938x MBHC/Type-C fixes; software A2DP strips offload-only `LHDCv2/v3/v5` stubs and fixes the HIDL 15 s disconnect watchdog (sustained AAC playback verified). Physical Type-C wired earphone plug/unplug remains to be tested. |
| **Front/Rear Cameras, AF, Video & Torch** | Working | Mainline `camss` + rear `OV13B10` (13MP) + `DW9714` Tenengrad contrast AF + front `OV8856` (8MP) + `PM8150L` flash LED + custom soft-ISP Camera HAL3 |
| **Venus Hardware Video Codec** | Direct decoding verified, app playback verified | YV12/NV12 texture import and SurfaceFlinger crash (Issue #1) resolved; Widevine AIDL retry loop removed; Douyin and Hongguo continuous playback verified. |
| **Wi-Fi 6 (`QCA6390`) & Xiaomi HyperConnect** | Verified (`s2idle` WoW) | `ath11k_pci` with signed CN regulatory database and true QCA6390 `s2idle` WoW suspend/resume (zero disconnect across suspend cycles). |
| **Bluetooth (`QCA6390`)** | Audio & HID keyboard verified | `ITouchFeature/default` shim resolves HID keyboard hang/no-input; Turnip BGRA pointer mapping fixes touchpad cursor soft-reboot. Physical Bluetooth touchpad sleep reconnect remains to be tested. |
| **SLPI sensors, Thermal & Folio Switches** | Verified | 45 sensors + `SW_LID`/`SW_TABLET_MODE` + AIDL `IThermal/default` + read-only `/sys/class/thermal/thermal_message/*` backed by real thermal zones (`0` framework `ENOENT` spam). |
| **Dual-Cell Fuel Gauge, 67W PD & Backlight** | Verified | Dual `bq27z561` + stock 4.45 V float / 4.40 V recharge / full HW+SW JEITA (`100% Full`); 67W Mi-PD pre-attach Hard Reset fix, PPS 6 s keepalive & read-only `67W Max` badge (`<=4.45 V`); `KTZ8866` 11-bit backlight. Low-battery `<80%` dual-pump curve & overnight unplugged soak remain to be tracked. |
| **Lock screen, Keystore and Xiaomi services** | Native services registered | Android uses the original Gatekeeper and Keymaster HALs. Shared-secret negotiation, Xiaomi setup wizard and Douyin QR login verified. |
| **Type-C, OTG & Windows 11 480 Mbps MTP** | Verified (Win11 + macOS + OTG) | ConfigFS `ffs.adb`/`ffs.mtp` clean unbind, USB2 gadget LPM disabled (`DCFG.LPMCap=0`), stock HS-PHY eye tuning restored (`0066`): Windows 11 480 Mbps MTP, macOS MTP and FAT32 OTG drive verified. |
| **Fingerprint, Face & Root Modules** | FPC1540 / Face / Magisk+LSPosed verified | Stock `FPC1540` load/reset/wake alignment (FPC/Goodix mutually exclusive), 2D software face unlock, and Magisk 31.1 + ZygiskNext + LSPosed full activation verified. Goodix hardware batch remains untested. |

## Credits

See [`docs/REFERENCES.md`](docs/REFERENCES.md) for detailed component mapping and license verification:

1. **[Linux Kernel Stable (`linux-6.18.y` / v6.18.32)](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git)** (`GPL-2.0-only`) — Upstream `SM8250` platform, `drm/msm`, `q6dsp`, `cs35l41`, `ath11k`, `hci_qca`, `venus`, `camss`, `ov13b10`, `ov8856`, `dw9714`, `ktz8866`, `bq27xxx`, and base `sm8250-xiaomi-elish` DTS.
2. **[SM8250 Mainline & postmarketOS Community (`sm8250-mainline/linux` / `pmaports`)](https://gitlab.com/sm8250-mainline/linux)** (`GPL-2.0-only`) — Thanks to Jianhua Lu (`lujianhua000`) and SM8250 Mainline / [postmarketOS](https://gitlab.postmarketos.org/postmarketOS/pmaports) contributors for `xiaomi-elish` device-tree bringup, dual-DSI C-PHY `panel-novatek-nt36523`, and 8× `CS35L41` speaker topology.
3. **[Xiaomi Kernel OpenSource (`elish-r-oss`)](https://github.com/MiCode/Xiaomi_Kernel_OpenSource/tree/elish-r-oss)** (`GPL-2.0-only`) — Reference stock kernel and Novatek `nt36523` SPI no-flash TDDI touch/stylus driver (forward-ported to Linux 6.18 in `src/kernel/drivers/input/touchscreen/nt36523/`).
4. **[HexagonRPC (`linux-msm/hexagonrpc`)](https://github.com/linux-msm/hexagonrpc)** (`GPL-3.0-or-later`) — Reverse FastRPC filesystem/memory daemon by The Sensor Shell Contributors (`src/hexagonrpc/`).
5. **[Mesa 3D Freedreno / Turnip (`mesa`)](https://gitlab.freedesktop.org/mesa/mesa)** (`MIT`) — Open-source Adreno 650 `Turnip` Vulkan 1.3 driver and `u_gralloc` linear modifier bridge (`patches/0002-mesa-turnip-elish618-gralloc-linear.patch`).
6. **[ANGLE — Almost Native Graphics Layer Engine](https://chromium.googlesource.com/angle/angle)** (`BSD-3-Clause`) — OpenGL ES-on-Vulkan translation paired with `src/graphics/elish618_gles_shim.c`.
7. **[Android Open Source Project (AOSP)](https://android.googlesource.com/)** (`Apache-2.0` / `GPL-2.0-only`) — Hardware AIDL specifications, software KeyMint reference libraries, `libdrm` headers, and staging `ashmem` (`src/ashmem_elish/`).
8. **[Magisk (`topjohnwu/Magisk`)](https://github.com/topjohnwu/Magisk)** (`GPL-3.0-or-later`) — Ramdisk `overlay.d` early-init injection and `resetprop` mechanism.

---

## License

- Original code and kernel patches in this repository are licensed under **GPL-2.0-only**; bundled or derived third-party components retain their respective open-source licenses (see [`LICENSE`](LICENSE), [`NOTICE`](NOTICE), and `src/hexagonrpc/COPYING`).
- Always back up and verify your device's stock `boot`, `vendor_boot`, and `dtbo` partitions via `./scripts/backup-device.sh` before flashing.

See [face component licenses](docs/FACE-LICENSES.txt) for OpenCV, YuNet, SFace and libc++.
