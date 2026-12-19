#!/usr/bin/env python3
"""Repack the existing enuma diagnostic boot image with an ABL-adapted DTB.

Only the appended DTB changes. Kernel, ramdisk, cmdline and OS version are
copied byte-for-byte from the previously tested diagnostic image, keeping the
next fastboot test comparable to the previous one.
"""

import argparse
import hashlib
import importlib.util
import struct
import sys
from pathlib import Path

PAGE = 4096
BOOT_MAGIC = b"ANDROID!"


def load_packer(path: str):
    spec = importlib.util.spec_from_file_location("enuma_diag_packer", path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def sha256(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def unpack_v0(path: str) -> dict:
    data = Path(path).read_bytes()
    if data[:8] != BOOT_MAGIC:
        raise ValueError("old boot image magic mismatch")
    ksize, _kernel_addr, rsize = struct.unpack_from("<3I", data, 8)
    os_version = struct.unpack_from("<I", data, 44)[0]
    if struct.unpack_from("<I", data, 40)[0] != 0:
        raise ValueError("unexpected non-zero unused field in boot header v0")
    kernel = data[PAGE : PAGE + ksize]
    ramdisk_off = PAGE + ((ksize + PAGE - 1) // PAGE) * PAGE
    ramdisk = data[ramdisk_off : ramdisk_off + rsize]
    if len(kernel) != ksize or len(ramdisk) != rsize:
        raise ValueError("truncated old boot image")
    cmdline = (data[64:576] + data[608:2144]).split(b"\0", 1)[0]
    if not cmdline:
        raise ValueError("old boot cmdline empty")
    # Old diagnostic images append the DTB to the raw arm64 Image payload.
    # The Image contains false-positive FDT magics; only accept a header whose
    # total-size exactly covers the remaining payload and has valid blocks.
    if b"ARMd" not in kernel[56:60]:
        raise ValueError("old kernel payload is not an uncompressed arm64 Image")
    dtb_off = -1
    pos = kernel.find(b"\xd0\x0d\xfe\xed")
    while pos >= 0:
        if pos + 40 <= len(kernel):
            total, off_struct, off_strings = struct.unpack_from(">3I", kernel, pos + 4)
            size_strings, size_struct = struct.unpack_from(">2I", kernel, pos + 32)
            if (
                total == len(kernel) - pos
                and 40 <= total <= 4 * 1024 * 1024
                and off_struct + size_struct <= total
                and off_strings + size_strings <= total
            ):
                dtb_off = pos
        pos = kernel.find(b"\xd0\x0d\xfe\xed", pos + 1)
    if dtb_off < 0:
        raise ValueError("old kernel payload has no valid appended DTB")
    return {
        "kernel": kernel[:dtb_off],
        "ramdisk": ramdisk,
        "os_version": os_version,
        "cmdline": cmdline,
        "old_dtb": kernel[dtb_off:],
    }


def main() -> int:
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--old-boot", required=True)
    p.add_argument("--dtb", required=True)
    p.add_argument("--packer", required=True)
    p.add_argument("--out", required=True)
    args = p.parse_args()

    packer = load_packer(args.packer)
    old = unpack_v0(args.old_boot)
    dtb = Path(args.dtb).read_bytes()
    if dtb[:4] != b"\xd0\x0d\xfe\xed":
        raise ValueError("candidate ABL DTB magic mismatch")
    # Keep ramoops parameters identical to the previous diagnostic image.
    dtb = packer.patch_dtb_ramoops(dtb)
    image = packer.pack_boot_v0(
        old["kernel"], old["ramdisk"], dtb, old["os_version"], old["cmdline"]
    )
    Path(args.out).parent.mkdir(parents=True, exist_ok=True)
    Path(args.out).write_bytes(image)

    print(f"out={args.out}")
    print(f"size={len(image)}")
    print(f"sha256={sha256(image)}")
    print(f"kernel_sha256={sha256(old['kernel'])}")
    print(f"ramdisk_sha256={sha256(old['ramdisk'])}")
    print(f"old_dtb_sha256={sha256(old['old_dtb'])}")
    print(f"new_dtb_sha256={sha256(dtb)}")
    print(f"cmdline={old['cmdline'].decode('utf-8', 'replace')}")
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except Exception as exc:
        print(f"error: {exc}", file=sys.stderr)
        raise SystemExit(1)
