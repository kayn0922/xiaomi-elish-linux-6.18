#!/usr/bin/env python3
"""Build a temporary enuma Linux boot image with early recovery ADB diagnostics."""

import argparse
import gzip
import hashlib
import os
import re
import struct
import sys

PAGE = 4096
BOOT_MAGIC = b"ANDROID!"
VNDR_MAGIC = b"VNDRBOOT"


def align(n: int, a: int = 4) -> int:
    return (n + a - 1) & ~(a - 1)


def read_boot_v3(path: str) -> tuple[bytes, bytes, int]:
    data = open(path, "rb").read()
    if data[:8] != BOOT_MAGIC:
        raise ValueError("base boot magic mismatch")
    ksize, rsize, os_version, header_size = struct.unpack_from("<4I", data, 8)
    version = struct.unpack_from("<I", data, 40)[0]
    if version != 3 or header_size != 1580:
        raise ValueError(f"expected boot header v3, got v{version} header_size={header_size}")
    ramdisk_off = PAGE + align(ksize, PAGE)
    kernel = data[PAGE : PAGE + ksize]
    ramdisk = data[ramdisk_off : ramdisk_off + rsize]
    if len(kernel) != ksize or len(ramdisk) != rsize:
        raise ValueError("truncated base boot image")
    return data[:PAGE], ramdisk, os_version


def vendor_info(path: str) -> dict:
    data = open(path, "rb").read()
    if data[:8] != VNDR_MAGIC:
        raise ValueError("base vendor_boot magic mismatch")
    version, page, kernel_addr, ramdisk_addr, vram_size = struct.unpack_from("<5I", data, 8)
    if version != 3 or page != PAGE:
        raise ValueError(f"expected vendor_boot v3/page 4096, got v{version}/page={page}")
    cmdline = data[28:2076].split(b"\0", 1)[0]
    tags_addr = struct.unpack_from("<I", data, 2076)[0]
    name = data[2080:2096]
    header_size, dtb_size, dtb_addr = struct.unpack_from("<IIQ", data, 2096)
    vram_off = align(header_size, page)
    dtb_off = vram_off + align(vram_size, page)
    dtb = data[dtb_off : dtb_off + dtb_size]
    if len(dtb) != dtb_size:
        raise ValueError("vendor_boot DTB is truncated")
    return {
        "page": page,
        "kernel_addr": kernel_addr,
        "ramdisk_addr": ramdisk_addr,
        "vram_size": vram_size,
        "vram": data[vram_off : vram_off + vram_size],
        "cmdline": cmdline,
        "tags_addr": tags_addr,
        "name": name,
        "header_size": header_size,
        "dtb_size": dtb_size,
        "dtb_addr": dtb_addr,
        "dtb": dtb,
    }


def patch_dtb_ramoops(blob: bytes) -> bytes:
    if len(blob) < 40:
        raise ValueError("truncated DTB header")
    magic, total, off_struct, off_strings, off_rsv, version, last_comp, boot_cpu, size_strings, size_struct = struct.unpack_from(">10I", blob)
    if magic != 0xD00DFEED or total > len(blob) or off_struct + size_struct > total or off_strings + size_strings > total:
        raise ValueError("invalid DTB header or block bounds")
    strings = bytearray(blob[off_strings : off_strings + size_strings])
    name_offsets = {}
    cursor = 0
    for item in strings.split(b"\0"):
        if item:
            name_offsets[item.decode("utf-8", "replace")] = cursor
        cursor += len(item) + 1

    target = "/reserved-memory/ramoops@b0000000"
    wanted = {"record-size": 0, "console-size": 0x200000, "pmsg-size": 0x200000, "ecc-size": 0}
    found_node = False
    seen = set()
    stack = []
    output = bytearray()
    pos = off_struct
    struct_end = off_struct + size_struct

    def emit_u32(value: int) -> None:
        output.extend(struct.pack(">I", value))

    def emit_prop(name: str, value: bytes) -> None:
        if name not in name_offsets:
            name_offsets[name] = len(strings)
            strings.extend(name.encode("ascii") + b"\0")
        emit_u32(3)
        output.extend(struct.pack(">II", len(value), name_offsets[name]))
        output.extend(value)
        output.extend(b"\0" * ((-len(output)) & 3))

    while pos < struct_end:
        token = struct.unpack_from(">I", blob, pos)[0]
        pos += 4
        if token == 1:
            emit_u32(token)
            end = blob.index(0, pos, struct_end)
            node = blob[pos:end].decode("utf-8", "replace")
            name_bytes = blob[pos : end + 1]
            output.extend(name_bytes)
            output.extend(b"\0" * ((-(off_struct + len(output))) & 3))
            pos = (end + 4) & ~3
            stack.append(node)
            path = "/" + "/".join(part for part in stack if part)
            if path == target:
                found_node = True
        elif token == 2:
            path = "/" + "/".join(part for part in stack if part)
            if path == target:
                for name, value in wanted.items():
                    if name not in seen:
                        if name not in name_offsets:
                            name_offsets[name] = len(strings)
                            strings.extend(name.encode("ascii") + b"\0")
                        emit_prop(name, struct.pack(">I", value))
                        seen.add(name)
            emit_u32(token)
            if stack:
                stack.pop()
        elif token == 3:
            if pos + 8 > struct_end:
                raise ValueError("truncated DTB property")
            length, nameoff = struct.unpack_from(">II", blob, pos)
            pos += 8
            if nameoff >= len(blob) - off_strings:
                raise ValueError("invalid DTB property name offset")
            name_end = blob.index(0, off_strings + nameoff, off_strings + size_strings)
            name = blob[off_strings + nameoff : name_end].decode("utf-8", "replace")
            value = blob[pos : pos + length]
            if len(value) != length:
                raise ValueError("truncated DTB property value")
            pos = (pos + length + 3) & ~3
            path = "/" + "/".join(part for part in stack if part)
            if path == target and name == "reg":
                if len(value) != 16 or value != bytes.fromhex("00000000b00000000000000000400000"):
                    raise ValueError("candidate ramoops reservation differs from expected enuma range")
            elif path == target and name in wanted:
                value = struct.pack(">I", wanted[name])
                seen.add(name)
            emit_prop(name, value)
        elif token == 4:
            emit_u32(token)
            continue
        elif token == 9:
            emit_u32(token)
            break
        else:
            raise ValueError(f"unsupported DTB token {token}")

    if not found_node:
        raise ValueError(f"DTB node {target} not found")
    if seen != set(wanted):
        raise ValueError(f"failed to set ramoops properties: {sorted(set(wanted) - seen)}")

    rsv_end = off_rsv
    while rsv_end + 16 <= total and blob[rsv_end : rsv_end + 16] != b"\0" * 16:
        rsv_end += 16
    if rsv_end + 16 > total:
        raise ValueError("DTB reserve map terminator not found")
    reserve = blob[off_rsv : rsv_end + 16]
    new_off_rsv = 40
    new_off_struct = (new_off_rsv + len(reserve) + 7) & ~7
    new_off_strings = new_off_struct + len(output)
    new_total = new_off_strings + len(strings)
    header = struct.pack(
        ">10I", 0xD00DFEED, new_total, new_off_struct, new_off_strings, new_off_rsv,
        version, last_comp, boot_cpu, len(strings), len(output),
    )
    result = bytearray(header)
    result.extend(reserve)
    result.extend(b"\0" * (new_off_struct - len(result)))
    result.extend(output)
    result.extend(strings)
    return bytes(result)


def cpio_entry(name: str, mode: int, data: bytes = b"", ino: int = 1) -> bytes:
    name_b = name.encode("utf-8") + b"\0"
    nlink = 2 if (mode & 0o170000) == 0o040000 else 1
    hdr = (
        f"070701{ino:08x}{mode:08x}0000000000000000{nlink:08x}"
        f"00000000{len(data):08x}00000000000000000000000000000000"
        f"{len(name_b):08x}00000000"
    ).encode("ascii")
    entry = hdr + name_b
    entry += b"\0" * (align(len(entry)) - len(entry))
    entry += data
    entry += b"\0" * (align(len(entry)) - len(entry))
    return entry


def parse_newc(buf: bytes) -> list[tuple[str, bytes]]:
    out = []
    pos = 0
    while pos < len(buf):
        while pos < len(buf) and buf[pos] == 0:
            pos += 1
        if pos >= len(buf):
            break
        if pos + 110 > len(buf) or buf[pos : pos + 6] not in (b"070701", b"070702"):
            raise ValueError(f"invalid cpio header at offset 0x{pos:x}")
        size = int(buf[pos + 54 : pos + 62], 16)
        namesize = int(buf[pos + 94 : pos + 102], 16)
        name_start = pos + 110
        name_end = name_start + namesize
        data_start = align(name_end)
        end = align(data_start + size)
        if end > len(buf):
            raise ValueError("truncated cpio entry")
        name = buf[name_start : name_end - 1].decode("utf-8", "surrogateescape")
        if name == "TRAILER!!!":
            break
        out.append((name.lstrip("./"), buf[pos:end]))
        pos = end
    return out


def file_entry(entries: list[tuple[str, bytes]], path: str, data: bytes, mode: int, ino: int) -> None:
    raw = cpio_entry(path, mode, data, ino)
    for idx, (old, _) in enumerate(entries):
        if old == path:
            entries[idx] = (path, raw)
            return
    entries.append((path, raw))


def cpio_file_map(buf: bytes) -> dict[str, bytes]:
    return {name: cpio_data(entry) for name, entry in parse_newc(buf)}


def patch_init_rc(data: bytes) -> bytes:
    text = data.decode("utf-8", "replace")
    old = "    setprop sys.usb.configfs 0"
    if old not in text:
        raise ValueError("stock init.rc USB configfs initialization anchor not found")
    text = text.replace(old, "    setprop sys.usb.configfs 1", 1)
    if "import /init.enuma618diag.rc" not in text:
        text = text.rstrip() + "\n\nimport /init.enuma618diag.rc\n"
    usb_mount = "    mount configfs none /config"
    if usb_mount not in text:
        raise ValueError("stock configfs mount action not found")
    text = text.replace(usb_mount, usb_mount + "\n    setprop sys.usb.ffs.ready 1", 1)
    marker = "on property:sys.usb.config=adb && property:sys.usb.ffs.ready=1 && property:sys.usb.configfs=1"
    if marker not in text:
        raise ValueError("stock init.rc configfs ADB trigger not found")
    return text.encode("utf-8")


def merge_stock_ramdisk(ramdisk: bytes, overlay_path: str) -> bytes:
    raw = gzip.decompress(ramdisk) if ramdisk[:2] == b"\x1f\x8b" else ramdisk
    entries = parse_newc(raw)
    names = {name for name, _ in entries}
    if "system/bin/adbd" not in names or "system/bin/init" not in names:
        raise ValueError("stock recovery ramdisk missing stock init/adbd binaries")
    if not any(name in names for name in ("system/bin/linker64", "system/bin/linker")):
        raise ValueError("stock recovery ramdisk missing dynamic linker")
    if "system/lib64/libadbd_auth.so" not in names or "system/lib64/libadbd_fs.so" not in names:
        raise ValueError("stock recovery ramdisk missing adbd shared libraries")
    for required in ("system/etc/init/hw/init.rc", "init.recovery.qcom.rc"):
        if required not in names:
            raise ValueError(f"stock recovery ramdisk missing required init file: {required}")
    rc_candidates = ["system/etc/init/hw/init.rc", "init.rc"]
    rc_name = next((name for name in rc_candidates if name in names), None)
    if rc_name is None:
        raise ValueError("stock recovery init.rc not found")
    rc_entry = next(raw_entry for name, raw_entry in entries if name == rc_name)
    rc_data = cpio_data(rc_entry)
    patched_rc = patch_init_rc(rc_data)
    file_entry(entries, rc_name, patched_rc, 0o100744, 990001)
    overlay = open(overlay_path, "rb").read()
    file_entry(entries, "init.enuma618diag.rc", overlay, 0o100644, 990002)
    merged = b"".join(raw_entry for _, raw_entry in entries) + cpio_entry("TRAILER!!!", 0, b"", 0)
    return gzip.compress(merged, compresslevel=6, mtime=0)


def cpio_data(raw: bytes) -> bytes:
    size = int(raw[54:62], 16)
    namesize = int(raw[94:102], 16)
    data_start = align(110 + namesize)
    return raw[data_start : data_start + size]


def pack_boot_v0(kernel: bytes, ramdisk: bytes, dtb: bytes, os_version: int, cmdline: bytes) -> bytes:
    # Legacy appended-DTB header. The supplied DTB is appended to the Image payload,
    # not placed in the v2/v3 boot header DTB field.
    if b"ARMd" not in kernel[56:60]:
        raise ValueError("kernel is not an uncompressed arm64 Image")
    appended_kernel = kernel + dtb
    cmd = cmdline[:1535]
    part1, part2 = cmd[:512], cmd[512:1536]
    hdr = bytearray(PAGE)
    hdr[:8] = BOOT_MAGIC
    struct.pack_into(
        "<10I", hdr, 8,
        len(appended_kernel), 0x00008000,
        len(ramdisk), 0x01000000,
        0, 0x00F00000, 0x00000100,
        PAGE, 0, os_version,
    )
    hdr[64 : 64 + len(part1)] = part1
    hdr[608 : 608 + len(part2)] = part2
    return (
        bytes(hdr)
        + appended_kernel
        + b"\0" * (align(len(appended_kernel), PAGE) - len(appended_kernel))
        + ramdisk
        + b"\0" * (align(len(ramdisk), PAGE) - len(ramdisk))
    )


def sha256(path: str) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1024 * 1024), b""):
            h.update(chunk)
    return h.hexdigest()


def main() -> int:
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--base-boot", required=True)
    p.add_argument("--base-vendor-boot", required=True)
    p.add_argument("--kernel", required=True)
    p.add_argument("--dtb", required=True)
    p.add_argument("--overlay", required=True)
    p.add_argument("--out", required=True)
    args = p.parse_args()

    base_header, stock_ramdisk, os_version = read_boot_v3(args.base_boot)
    vinfo = vendor_info(args.base_vendor_boot)
    kernel = open(args.kernel, "rb").read()
    dtb = open(args.dtb, "rb").read()
    if dtb[:4] != b"\xd0\x0d\xfe\xed":
        raise ValueError("candidate DTB magic mismatch")
    dtb = patch_dtb_ramoops(dtb)

    # A v0 appended-DTB boot image uses legacy header fields; preserve the stock
    # recovery ramdisk but carry over vendor_boot's bootargs for the selected kernel.
    ramdisk = merge_stock_ramdisk(stock_ramdisk, args.overlay)
    image = pack_boot_v0(kernel, ramdisk, dtb, os_version, vinfo["cmdline"])
    os.makedirs(os.path.dirname(os.path.abspath(args.out)), exist_ok=True)
    with open(args.out, "wb") as f:
        f.write(image)
    print(f"image={args.out}")
    print(f"size={len(image)}")
    print(f"sha256={sha256(args.out)}")
    print(f"stock_ramdisk={len(stock_ramdisk)} merged_ramdisk={len(ramdisk)}")
    print(f"kernel={len(kernel)} dtb={len(dtb)}")
    print(f"vendor_boot_dtb={len(vinfo['dtb'])} retained_in_boot={False}")
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except Exception as exc:
        print(f"error: {exc}", file=sys.stderr)
        raise SystemExit(1)
