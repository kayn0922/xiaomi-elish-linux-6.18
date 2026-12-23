#!/usr/bin/env python3
"""将主线图形栈、纯软 KeyMint/Gatekeeper、人脸解锁服务、固件映射与持久 ADB 打包进 Linux 6.18.32 boot v3 镜像。"""

import argparse
import gzip
import os
import re
import struct
import sys

BOOT_MAGIC = b"ANDROID!"
BOOT_V3_HEADER_SIZE = 1580
PAGE_SIZE = 4096
RAMDISK_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), "ramdisk")


def align_up(n: int, align: int) -> int:
    return (n + align - 1) & ~(align - 1)


def read_ramdisk_bytes(*rel_parts: str) -> bytes:
    with open(os.path.join(RAMDISK_DIR, *rel_parts), "rb") as f:
        return f.read()


def read_ramdisk_lines(*rel_parts: str) -> list[str]:
    text = read_ramdisk_bytes(*rel_parts).decode("utf-8")
    return [ln.strip() for ln in text.splitlines() if ln.strip() and not ln.strip().startswith("#")]


def build_init_rc_bytes(no_root: bool = False) -> bytes:
    disabled_svcs = read_ramdisk_lines("disabled_419_services.txt")
    header = "\n".join(
        f"service {svc} /system/bin/true\n    user nobody\n    override\n    disabled\n    oneshot\n"
        for svc in disabled_svcs
    )
    base_rc = read_ramdisk_bytes("init.elish618.base.rc").decode("utf-8")
    tail = ""
    if no_root:
        tail = (
            "\n# 无 Root 版在系统启动完成后停止 magiskd 并移除 su/magisk 入口\n"
            "on property:sys.boot_completed=1\n"
            "    exec u:r:magisk:s0 0 0 -- /system/bin/sh /debug_ramdisk/elish618_noroot.sh\n"
        )
    return (header + "\n" + base_rc + tail).encode("utf-8")


def patch_vendor_manifest(orig_xml_path: str) -> bytes:
    """将原厂 manifest.xml 中的 Keymaster/Gatekeeper 替换为纯软 AIDL，并裁剪主线无驱动的 4.19 阻塞型 HIDL 声明。"""
    with open(orig_xml_path, "r", encoding="utf-8") as f:
        patched = f.read()

    for hal_name in read_ramdisk_lines("vintf", "stripped_419_hals.txt"):
        hpat = re.compile(
            r"\s*<hal format=\"(?:hidl|aidl)\">\s*<name>" + re.escape(hal_name) + r"</name>.*?</hal>",
            re.DOTALL,
        )
        patched = hpat.sub("", patched)

    km_pat = re.compile(
        r"\s*<hal format=\"hidl\">\s*<name>android\.hardware\.keymaster</name>.*?</hal>",
        re.DOTALL,
    )
    if not km_pat.search(patched):
        raise ValueError("原厂 vendor manifest.xml 中未找到 android.hardware.keymaster 段")
    km_block = read_ramdisk_bytes("vintf", "keymint_block.xml").decode("utf-8")
    patched = km_pat.sub("\n" + km_block, patched, count=1)

    gk_pat = re.compile(
        r"\s*<hal format=\"hidl\">\s*<name>android\.hardware\.gatekeeper</name>.*?</hal>",
        re.DOTALL,
    )
    if gk_pat.search(patched):
        gk_bt_block = read_ramdisk_bytes("vintf", "gatekeeper_bt_block.xml").decode("utf-8")
        patched = gk_pat.sub("\n" + gk_bt_block, patched, count=1)

    return patched.encode("utf-8")


def cpio_entry(name: str, mode: int, data: bytes = b"", ino: int = 1) -> bytes:
    """构造单条 SVR4 newc cpio 归档记录。"""
    name_b = name.encode("utf-8") + b"\x00"
    nlink = 2 if (mode & 0o170000) == 0o040000 else 1
    hdr = (
        f"070701{ino:08x}{mode:08x}0000000000000000{nlink:08x}"
        f"00000000{len(data):08x}00000000000000000000000000000000"
        f"{len(name_b):08x}00000000"
    ).encode("ascii")
    entry = hdr + name_b
    entry += b"\x00" * (align_up(len(entry), 4) - len(entry))
    entry += data
    entry += b"\x00" * (align_up(len(entry), 4) - len(entry))
    return entry


def build_overlay_cpio(
    adbd_dir: str,
    keymint_bin: str,
    vendor_manifest_xml: str,
    graphics_dir: str,
    touch_ko: str,
    ashmem_ko: str,
    no_root: bool = False,
) -> bytes:
    """将 scripts/ramdisk 脚本、HAL 组件、内核模块与 VINTF 覆盖打包为独立 cpio 段。"""
    chunks = []
    ino = 900001
    for d in (
        "overlay.d",
        "overlay.d/sbin",
        "overlay.d/system",
        "overlay.d/system/etc",
        "overlay.d/system/etc/init",
        "overlay.d/system/etc/init/hw",
    ):
        chunks.append(cpio_entry(d, 0o040755, b"", ino))
        ino += 1

    chunks.append(cpio_entry("overlay.d/init.elish618.rc", 0o100644, build_init_rc_bytes(no_root=no_root), ino))
    ino += 1
    chunks.append(
        cpio_entry(
            "overlay.d/system/etc/init/hw/init.usb.configfs.rc",
            0o100644,
            read_ramdisk_bytes("init.usb.configfs.rc"),
            ino,
        )
    )
    ino += 1

    ramdisk_scripts = [
        "elish618_early.sh",
        "elish618_common.sh",
        "elish618_otg.sh",
        "elish618_office_index.sh",
        "elish618_bt_audio.sh",
        "elish618_props.sh",
        "elish618_postfsdata.sh",
        "elish618_keymint.sh",
        "elish618_cam.sh",
        "elish618_adb.sh",
        "elish618_adb_guardian.sh",
        "elish618_watchdog.sh",
    ]
    if no_root:
        ramdisk_scripts.append("elish618_noroot.sh")
    for sname in ramdisk_scripts:
        chunks.append(cpio_entry(f"overlay.d/sbin/{sname}", 0o100755, read_ramdisk_bytes(sname), ino))
        ino += 1

    if os.path.isfile(keymint_bin) and os.path.isfile(vendor_manifest_xml):
        with open(keymint_bin, "rb") as f:
            chunks.append(cpio_entry("overlay.d/sbin/elish618_keymint", 0o100755, f.read(), ino))
            ino += 1
        chunks.append(
            cpio_entry("overlay.d/sbin/vendor_manifest_618.xml", 0o100644, patch_vendor_manifest(vendor_manifest_xml), ino)
        )
        ino += 1

    if touch_ko and os.path.isfile(touch_ko):
        with open(touch_ko, "rb") as f:
            chunks.append(cpio_entry("overlay.d/sbin/nt36523_ts.ko", 0o100644, f.read(), ino))
            ino += 1
        # K81A 的 CSOT 取原厂 fw-name。fw-pen-name 的 0x35 在唤醒后出现 FD 看门狗。
        # BOE 没有实机对照，保留原先的手写笔固件。
        for fw_rel, stock_name in (
            ("nt36523-csot.bin", "novatek_nt36523_k81a_fw01.bin"),
            ("nt36523-boe.bin", "novatek_nt36523_k81a_fw02_pen.bin"),
        ):
            fw_p = os.path.join("firmware", "novatek", stock_name)
            if os.path.isfile(fw_p):
                with open(fw_p, "rb") as f:
                    chunks.append(cpio_entry(f"overlay.d/sbin/{fw_rel}", 0o100644, f.read(), ino))
                    ino += 1

    if ashmem_ko and os.path.isfile(ashmem_ko):
        with open(ashmem_ko, "rb") as f:
            chunks.append(cpio_entry("overlay.d/sbin/ashmem_linux.ko", 0o100644, f.read(), ino))
            ino += 1

    for vko in ("elish_dual_fg.ko", "qcomtee.ko", "v4l2-mem2mem.ko", "videobuf2-dma-contig.ko", "venus-core.ko", "venus-dec.ko", "venus-enc.ko"):
        vp = os.path.join("dist", vko)
        if os.path.isfile(vp):
            with open(vp, "rb") as f:
                chunks.append(cpio_entry(f"overlay.d/sbin/{vko}", 0o100644, f.read(), ino))
                ino += 1

    if graphics_dir and os.path.isdir(graphics_dir):
        gfx_items = [
            ("vulkan.adreno.so",             "overlay.d/sbin/vulkan.adreno.so", 0o100644),
            ("lib64/mapper.elish618.so",     "overlay.d/sbin/mapper64.elish618.so", 0o100644),
            ("lib32/mapper.elish618.so",     "overlay.d/sbin/mapper32.elish618.so", 0o100644),
            ("lib64/libGLESv2.so",           "overlay.d/sbin/libGLESv2.so", 0o100644),
            ("lib64/libGLESv3.so",           "overlay.d/sbin/libGLESv3.so", 0o100644),
            ("lib64/camera.qcom.so",         "overlay.d/sbin/camera.qcom.so", 0o100644),
            ("lib64/libcameraopt_jni.so",    "overlay.d/sbin/libcameraopt_jni.so", 0o100644),
            ("lib64/audio.primary.kona.so",  "overlay.d/sbin/audio64.primary.kona.so", 0o100644),
            ("lib32/audio.primary.kona.so",  "overlay.d/sbin/audio32.primary.kona.so", 0o100644),
            ("elish618_touch_settings.jar",  "overlay.d/sbin/elish618_touch_settings.jar", 0o100644),
            ("elish618_allocator",           "overlay.d/sbin/elish618_allocator", 0o100755),
            ("elish618_composer3",           "overlay.d/sbin/elish618_composer3", 0o100755),
            ("elish618_gatekeeper",          "overlay.d/sbin/elish618_gatekeeper", 0o100755),
            ("elish618_gpumem_bpf",          "overlay.d/sbin/elish618_gpumem_bpf", 0o100755),
            ("elish618_bluetooth",           "overlay.d/sbin/elish618_bluetooth", 0o100755),
            ("elish618_hexagonrpcd",         "overlay.d/sbin/elish618_hexagonrpcd", 0o100755),
        ]
        splash_p = os.path.join("assets", "splash_hyperos.rle")
        if os.path.isfile(splash_p):
            with open(splash_p, "rb") as f:
                chunks.append(cpio_entry("overlay.d/sbin/splash_hyperos.rle", 0o100644, f.read(), ino))
                ino += 1
        for rel, dst, mode in gfx_items:
            src_p = os.path.join(graphics_dir, rel)
            if not os.path.isfile(src_p):
                raise FileNotFoundError(f"缺少主线用户态组件: {src_p}")
            with open(src_p, "rb") as f:
                chunks.append(cpio_entry(dst, mode, f.read(), ino))
                ino += 1

        for vxml, dst_name in (
            ("mapper5.xml", "vintf_mapper5_618.xml"),
            ("allocator.xml", "vintf_allocator_618.xml"),
            ("composer3.xml", "vintf_composer3_618.xml"),
        ):
            chunks.append(cpio_entry(f"overlay.d/sbin/{dst_name}", 0o100644, read_ramdisk_bytes("vintf", vxml), ino))
            ino += 1

    adbd_bin = os.path.join(adbd_dir, "bin", "adbd")
    lib_dir = os.path.join(adbd_dir, "lib64")
    if not os.path.isfile(adbd_bin):
        raise FileNotFoundError(f"缺少原生 Android 17 adbd: {adbd_bin}")
    with open(adbd_bin, "rb") as f:
        chunks.append(cpio_entry("overlay.d/sbin/adbd_elish", 0o100755, f.read(), ino))
        ino += 1

    for fname in sorted(os.listdir(lib_dir)):
        if fname.endswith(".so"):
            with open(os.path.join(lib_dir, fname), "rb") as f:
                chunks.append(cpio_entry(f"overlay.d/sbin/{fname}", 0o100644, f.read(), ino))
                ino += 1

    chunks.append(cpio_entry("TRAILER!!!", 0, b"", 0))
    return b"".join(chunks)


def parse_newc_cpio_entries(buf: bytes) -> list[tuple[str, bytes]]:
    """解析一个或多个拼接的 SVR4 newc cpio 归档，保留原始条目字节并跳过 TRAILER!!!。"""
    entries: list[tuple[str, bytes]] = []
    pos = 0
    total = len(buf)
    while pos < total:
        while pos < total and buf[pos] == 0:
            pos += 1
        if pos >= total:
            break
        if pos + 110 > total or buf[pos : pos + 6] not in (b"070701", b"070702"):
            raise ValueError(f"偏移 0x{pos:x} 处不是有效的 newc cpio 头: {buf[pos : pos + 6]!r}")
        filesize = int(buf[pos + 54 : pos + 62], 16)
        namesize = int(buf[pos + 94 : pos + 102], 16)
        name_start = pos + 110
        name_end = name_start + namesize
        hdr_end = align_up(name_end, 4)
        data_end = hdr_end + filesize
        next_pos = align_up(data_end, 4)
        if next_pos > total:
            raise ValueError(f"偏移 0x{pos:x} 处的 cpio 条目越界 ({next_pos} > {total})")
        raw_name = buf[name_start : name_end - 1].decode("utf-8", errors="surrogateescape")
        if raw_name != "TRAILER!!!":
            norm_name = raw_name.lstrip("./")
            entries.append((norm_name, buf[pos:next_pos]))
        pos = next_pos
    return entries


def merge_ramdisk_with_overlay_gz(orig_ramdisk: bytes, overlay_cpio: bytes) -> bytes:
    """将原机 gzip ramdisk 与 overlay.d cpio 合并为单一标准 gzip 流，确保 Magisk 修补不丢失覆盖层。"""
    orig_raw = gzip.decompress(orig_ramdisk) if orig_ramdisk[:2] == b"\x1f\x8b" else orig_ramdisk
    merged = parse_newc_cpio_entries(orig_raw)
    index_by_name = {name: idx for idx, (name, _) in enumerate(merged)}

    for name, raw_entry in parse_newc_cpio_entries(overlay_cpio):
        if name in index_by_name:
            merged[index_by_name[name]] = (name, raw_entry)
        else:
            index_by_name[name] = len(merged)
            merged.append((name, raw_entry))

    out_cpio = b"".join(raw_entry for _, raw_entry in merged) + cpio_entry("TRAILER!!!", 0, b"", 0)
    return gzip.compress(out_cpio, compresslevel=6, mtime=0)


def write_boot_v3_image(base_hdr: bytes, os_ver: int, kernel: bytes, new_ramdisk: bytes, out_path: str) -> None:
    hdr = bytearray(PAGE_SIZE)
    hdr[0:8] = BOOT_MAGIC
    struct.pack_into("<IIII", hdr, 8, len(kernel), len(new_ramdisk), os_ver, BOOT_V3_HEADER_SIZE)
    struct.pack_into("<I", hdr, 40, 3)
    hdr[44:1580] = base_hdr[44:1580]

    k_pad = b"\x00" * (align_up(len(kernel), PAGE_SIZE) - len(kernel))
    r_pad = b"\x00" * (align_up(len(new_ramdisk), PAGE_SIZE) - len(new_ramdisk))
    out_bytes = bytes(hdr) + kernel + k_pad + new_ramdisk + r_pad

    os.makedirs(os.path.dirname(os.path.abspath(out_path)), exist_ok=True)
    with open(out_path, "wb") as f:
        f.write(out_bytes)
    print(f"[boot v3] {out_path} ({len(out_bytes)} B) | kernel={len(kernel)} B, ramdisk={len(new_ramdisk)} B")


def pack_boot_v3_with_early_adb(
    base_boot: str,
    kernel_path: str,
    adbd_dir: str,
    keymint_bin: str,
    vendor_manifest_xml: str,
    graphics_dir: str,
    touch_ko: str,
    ashmem_ko: str,
    out_path: str,
    no_root: bool = False,
) -> None:
    with open(base_boot, "rb") as f:
        base_hdr = f.read(PAGE_SIZE)
        magic, orig_ksize, orig_rsize, os_ver, _ = struct.unpack("<8sIIII", base_hdr[:24])
        if magic != BOOT_MAGIC:
            raise ValueError(f"无效 boot 镜像魔数: {magic!r}")
        f.seek(PAGE_SIZE + align_up(orig_ksize, PAGE_SIZE))
        orig_ramdisk = f.read(orig_rsize)

    with open(kernel_path, "rb") as f:
        kernel = f.read()

    overlay_cpio = build_overlay_cpio(
        adbd_dir, keymint_bin, vendor_manifest_xml, graphics_dir, touch_ko, ashmem_ko, no_root=no_root
    )
    merged_gz = merge_ramdisk_with_overlay_gz(orig_ramdisk, overlay_cpio)
    write_boot_v3_image(base_hdr, os_ver, kernel, merged_gz, out_path)


def pack_stock_419_early_adb(base_boot: str, adbd_dir: str, out_path: str) -> None:
    with open(base_boot, "rb") as f:
        base_hdr = f.read(PAGE_SIZE)
        magic, orig_ksize, orig_rsize, os_ver, _ = struct.unpack("<8sIIII", base_hdr[:24])
        if magic != BOOT_MAGIC:
            raise ValueError(f"无效 boot 镜像魔数: {magic!r}")
        f.seek(PAGE_SIZE)
        orig_kernel = f.read(orig_ksize)
        f.seek(PAGE_SIZE + align_up(orig_ksize, PAGE_SIZE))
        orig_ramdisk = f.read(orig_rsize)

    chunks = []
    ino = 910001
    for d in ("overlay.d", "overlay.d/sbin"):
        chunks.append(cpio_entry(d, 0o040755, b"", ino))
        ino += 1
    chunks.append(cpio_entry("overlay.d/init.elish419adb.rc", 0o100644, read_ramdisk_bytes("stock419", "init.elish419adb.rc"), ino))
    ino += 1
    chunks.append(cpio_entry("overlay.d/sbin/elish419_adb.sh", 0o100755, read_ramdisk_bytes("stock419", "elish419_adb.sh"), ino))
    ino += 1

    with open(os.path.join(adbd_dir, "bin", "adbd"), "rb") as f:
        chunks.append(cpio_entry("overlay.d/sbin/adbd_elish", 0o100755, f.read(), ino))
        ino += 1
    lib_dir = os.path.join(adbd_dir, "lib64")
    for fname in sorted(os.listdir(lib_dir)):
        if fname.endswith(".so"):
            with open(os.path.join(lib_dir, fname), "rb") as f:
                chunks.append(cpio_entry(f"overlay.d/sbin/{fname}", 0o100644, f.read(), ino))
                ino += 1
    chunks.append(cpio_entry("TRAILER!!!", 0, b"", 0))

    merged_gz = merge_ramdisk_with_overlay_gz(orig_ramdisk, b"".join(chunks))
    write_boot_v3_image(base_hdr, os_ver, orig_kernel, merged_gz, out_path)


def resolve_default_base_boot() -> str:
    env_serial = os.environ.get("ANDROID_SERIAL", "").strip()
    if env_serial:
        cand = os.path.join("backups", env_serial, "boot_a.img")
        if os.path.isfile(cand):
            return cand
    if os.path.isdir("backups"):
        matches = [
            os.path.join("backups", d, "boot_a.img")
            for d in sorted(os.listdir("backups"))
            if os.path.isfile(os.path.join("backups", d, "boot_a.img"))
        ]
        if len(matches) == 1:
            return matches[0]
    raise RuntimeError("请通过 --base backups/<设备序列号>/boot_a.img 或 ANDROID_SERIAL 指定原机 boot_a.img 路径")


def main() -> int:
    p = argparse.ArgumentParser(description="打包带纯软 KeyMint V5、图形栈、人脸服务、触控与持久 ADB 的 Linux 6.18.32 boot v3 镜像")
    p.add_argument("--base", default=None)
    p.add_argument("--kernel", default="dist/Image")
    p.add_argument("--adbd-dir", default="build/adbd-apex")
    p.add_argument("--keymint-bin", default="build/elish618_keymint")
    p.add_argument("--vendor-manifest", default="build/vendor-manifest-orig.xml")
    p.add_argument("--graphics-dir", default="build/graphics")
    p.add_argument("--touch-ko", default="dist/nt36523_ts.ko")
    p.add_argument("--ashmem-ko", default="dist/ashmem_linux.ko")
    p.add_argument("--out", default="dist/boot-6.18.32-elish.img")
    p.add_argument("--no-root", action="store_true", help="生成开机完成后停止 magiskd 并移除 su/magisk 入口的无 Root 版 boot")
    p.add_argument("--stock-419-adb-only", action="store_true")
    args = p.parse_args()
    base_boot = args.base or resolve_default_base_boot()
    if args.stock_419_adb_only:
        pack_stock_419_early_adb(base_boot, args.adbd_dir, args.out)
        return 0
    pack_boot_v3_with_early_adb(
        base_boot, args.kernel, args.adbd_dir, args.keymint_bin,
        args.vendor_manifest, args.graphics_dir, args.touch_ko, args.ashmem_ko, args.out,
        no_root=args.no_root,
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
