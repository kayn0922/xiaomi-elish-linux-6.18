#!/usr/bin/env python3
"""Capture a host UART log and scan logs for enuma Linux 6.18 boot evidence.

Windows serial capture uses Win32 APIs from the Python standard library.
On non-Windows hosts, capture requires pyserial. Scanning needs no dependencies.
"""

from __future__ import annotations

import argparse
import ctypes
from ctypes import wintypes
from datetime import datetime, timezone
import hashlib
import json
import os
from pathlib import Path
import platform
import re
import sys
import time
from typing import Any

SCRIPT_VERSION = "1.0"
LOG_EXTENSIONS = {
    ".bin", ".dmesg", ".kmsg", ".log", ".out", ".raw", ".serial", ".txt", ".uart"
}

PATTERNS: list[tuple[str, str, re.Pattern[bytes]]] = [
    (
        "kernel_6_18_banner",
        "HIGH",
        re.compile(rb"\bLinux version\s+6\.18(?:\.\d+)?(?:[-+][A-Za-z0-9_.+-]*)?\b", re.I),
    ),
    (
        "kernel_4_19_banner",
        "OTHER_KERNEL",
        re.compile(rb"\bLinux version\s+4\.19(?:\.\d+)?(?:[-+][A-Za-z0-9_.+-]*)?\b", re.I),
    ),
    (
        "kernel_6_18_enuma_release",
        "HIGH",
        re.compile(rb"(?:^|\s)6\.18\.\d+-enuma(?:\s|$)", re.I),
    ),
    (
        "kernel_release_sysfs",
        "HIGH",
        re.compile(rb"^6\.18\.\d+-enuma$", re.M | re.I),
    ),
    (
        "diagnostic_post_fs_marker",
        "HIGH_STAGE",
        re.compile(rb"enuma618diag:\s*post-fs reached", re.I),
    ),
    (
        "ramoops_backend_registered",
        "SUPPORT",
        re.compile(rb"Registered\s+ramoops\s+as\s+persistent\s+store\s+backend", re.I),
    ),
    (
        "ramoops_probe_or_console",
        "SUPPORT",
        re.compile(rb"(?:ramoops.{0,120}(?:using|attached|registered|failed|error|probe)|console\s+\[pstore[^\]]*\]\s+enabled)", re.I),
    ),
    (
        "kernel_early_output",
        "KERNEL_STAGE",
        re.compile(
            rb"(?:Booting Linux on physical CPU|Kernel command line:|Run\s+/init\s+as\s+init process|Freeing unused kernel memory)",
            re.I,
        ),
    ),
    (
        "fastboot_ack_not_kernel_proof",
        "NOT_PROOF",
        re.compile(rb"(?:Booting\s+OKAY|Sending\s+['\"]boot['\"]|Finished\.\s+Total\s+time)", re.I),
    ),
]


def utc_now() -> str:
    return datetime.now(timezone.utc).isoformat(timespec="seconds")


def _line_excerpt(line: bytes, match: re.Match[bytes], base_offset: int) -> str:
    relative_start = match.start() - base_offset
    relative_end = match.end() - base_offset
    left = line[max(0, relative_start - 100) : relative_start].decode("utf-8", errors="replace")
    middle = match.group(0).decode("utf-8", errors="replace")
    right = line[relative_end : relative_end + 120].decode("utf-8", errors="replace")
    text = ("…" if relative_start > 100 else "") + left + middle + right
    text = text.replace("\x00", "·")
    text = " ".join(text.strip().split())
    return text[:280] + ("…" if len(text) > 280 else "")


def scan_bytes(data: bytes) -> dict[str, Any]:
    """Scan raw bytes without assuming text encoding or line delimiters."""
    findings: list[dict[str, Any]] = []
    for rule, level, pattern in PATTERNS:
        for match in pattern.finditer(data):
            start = data.rfind(b"\n", 0, match.start()) + 1
            end = data.find(b"\n", match.end())
            if end < 0:
                end = len(data)
            line = data[start:end].rstrip(b"\r")
            line_no = data.count(b"\n", 0, match.start()) + 1
            findings.append(
                {
                    "rule": rule,
                    "level": level,
                    "line": line_no,
                    "offset": match.start(),
                    "excerpt": _line_excerpt(line, match, start),
                }
            )
    findings.sort(key=lambda item: (item["offset"], item["rule"]))

    rules = {item["rule"] for item in findings}
    if "kernel_6_18_banner" in rules or "kernel_6_18_enuma_release" in rules:
        status = "high_confidence_6_18_signature_found"
        summary = "找到高置信 Linux 6.18 版本标识；核实文件对应本次启动段后，才能归属本次测试。"
    elif "diagnostic_post_fs_marker" in rules:
        status = "init_post_fs_reached_version_unverified"
        summary = "诊断 init 已到 post-fs；该标记本身不独立证明运行内核版本。"
    elif "kernel_early_output" in rules:
        status = "kernel_output_version_unknown"
        summary = "找到内核启动阶段输出，但没有确认 6.18 版本的标识。"
    elif "ramoops_backend_registered" in rules or "ramoops_probe_or_console" in rules:
        status = "ramoops_evidence_version_unknown"
        summary = "找到 ramoops/pstore 初始化线索，但无法单独确认其所属内核版本。"
    elif "kernel_4_19_banner" in rules:
        status = "other_kernel_4_19_signature"
        summary = "找到 Linux 4.19 版本标识；它不是本次 6.18 启动证据。"
    else:
        status = "no_reliable_6_18_evidence"
        summary = "未找到可靠的 6.18 启动标识。普通的“6.18”字符串或 Fastboot ACK 不计为启动证据。"

    if "kernel_6_18_banner" in rules and "kernel_4_19_banner" in rules:
        status = "mixed_kernel_version_signatures"
        summary = "同一文件中同时出现 4.19 与 6.18 版本标识；需按时间/启动段拆分，不能合并判定。"

    return {"status": status, "summary": summary, "findings": findings}


def iter_scan_paths(inputs: list[str], include_all: bool) -> tuple[list[Path], list[str]]:
    files: list[Path] = []
    errors: list[str] = []
    for raw in inputs:
        path = Path(raw).expanduser()
        if not path.exists():
            errors.append(f"路径不存在：{path}")
        elif path.is_file():
            files.append(path)
        elif path.is_dir():
            for child in path.rglob("*"):
                if child.is_file() and (include_all or child.suffix.lower() in LOG_EXTENSIONS):
                    files.append(child)
        else:
            errors.append(f"不是普通文件或目录：{path}")
    unique: dict[str, Path] = {}
    for path in files:
        unique[str(path.resolve()).casefold()] = path
    return sorted(unique.values(), key=lambda p: str(p).casefold()), errors


def scan_files(args: argparse.Namespace) -> int:
    files, errors = iter_scan_paths(args.paths, args.all_files)
    results: list[dict[str, Any]] = []
    max_bytes = args.max_file_mib * 1024 * 1024

    for error in errors:
        print(f"ERROR: {error}", file=sys.stderr)

    if not files:
        print("没有可扫描的日志文件。", file=sys.stderr)
        return 2

    for path in files:
        try:
            size = path.stat().st_size
            if size > max_bytes:
                result = {
                    "path": str(path),
                    "size_bytes": size,
                    "status": "skipped_file_too_large",
                    "summary": f"文件超过上限 {args.max_file_mib} MiB，未读取。",
                    "findings": [],
                }
            else:
                data = path.read_bytes()
                result = {
                    "path": str(path),
                    "size_bytes": size,
                    **scan_bytes(data),
                }
        except OSError as exc:
            result = {
                "path": str(path),
                "status": "read_error",
                "summary": f"读取失败：{exc}",
                "findings": [],
            }
        results.append(result)

        print(f"\n[{result['status']}] {path}")
        print(f"  {result['summary']}")
        for finding in result["findings"]:
            print(
                f"  {finding['level']:>11} line {finding['line']}: "
                f"{finding['rule']}: {finding['excerpt']}"
            )

    if args.report:
        report_path = Path(args.report).expanduser()
        report_path.parent.mkdir(parents=True, exist_ok=True)
        report = {
            "script_version": SCRIPT_VERSION,
            "generated_at_utc": utc_now(),
            "host": platform.platform(),
            "results": results,
            "errors": errors,
        }
        report_path.write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
        print(f"\nJSON 报告：{report_path}")

    if errors or any(result["status"] in ("read_error", "skipped_file_too_large") for result in results):
        return 2
    return 0


class DCB(ctypes.Structure):
    _fields_ = [
        ("DCBlength", wintypes.DWORD),
        ("BaudRate", wintypes.DWORD),
        ("Flags", wintypes.DWORD),
        ("wReserved", wintypes.WORD),
        ("XonLim", wintypes.WORD),
        ("XoffLim", wintypes.WORD),
        ("ByteSize", wintypes.BYTE),
        ("Parity", wintypes.BYTE),
        ("StopBits", wintypes.BYTE),
        ("XonChar", ctypes.c_char),
        ("XoffChar", ctypes.c_char),
        ("ErrorChar", ctypes.c_char),
        ("EofChar", ctypes.c_char),
        ("EvtChar", ctypes.c_char),
        ("wReserved1", wintypes.WORD),
    ]


class COMMTIMEOUTS(ctypes.Structure):
    _fields_ = [
        ("ReadIntervalTimeout", wintypes.DWORD),
        ("ReadTotalTimeoutMultiplier", wintypes.DWORD),
        ("ReadTotalTimeoutConstant", wintypes.DWORD),
        ("WriteTotalTimeoutMultiplier", wintypes.DWORD),
        ("WriteTotalTimeoutConstant", wintypes.DWORD),
    ]


def _win32_capture(port: str, baud: int, duration: float, out_file: Any, digest: Any) -> int:
    kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel32.CreateFileW.argtypes = [
        wintypes.LPCWSTR,
        wintypes.DWORD,
        wintypes.DWORD,
        wintypes.LPVOID,
        wintypes.DWORD,
        wintypes.DWORD,
        wintypes.HANDLE,
    ]
    kernel32.CreateFileW.restype = wintypes.HANDLE
    kernel32.GetCommState.argtypes = [wintypes.HANDLE, ctypes.POINTER(DCB)]
    kernel32.GetCommState.restype = wintypes.BOOL
    kernel32.SetCommState.argtypes = [wintypes.HANDLE, ctypes.POINTER(DCB)]
    kernel32.SetCommState.restype = wintypes.BOOL
    kernel32.SetCommTimeouts.argtypes = [wintypes.HANDLE, ctypes.POINTER(COMMTIMEOUTS)]
    kernel32.SetCommTimeouts.restype = wintypes.BOOL
    kernel32.ReadFile.argtypes = [
        wintypes.HANDLE,
        ctypes.c_void_p,
        wintypes.DWORD,
        ctypes.POINTER(wintypes.DWORD),
        wintypes.LPVOID,
    ]
    kernel32.ReadFile.restype = wintypes.BOOL
    kernel32.CloseHandle.argtypes = [wintypes.HANDLE]
    kernel32.CloseHandle.restype = wintypes.BOOL

    device = port if port.startswith("\\\\.\\") else f"\\\\.\\{port}"
    handle = kernel32.CreateFileW(device, 0x80000000, 0, None, 3, 0x00000080, None)
    invalid_handle = ctypes.c_void_p(-1).value
    if handle is None or ctypes.cast(handle, ctypes.c_void_p).value == invalid_handle:
        raise ctypes.WinError(ctypes.get_last_error(), f"打开串口 {port} 失败")

    count = 0
    try:
        dcb = DCB()
        dcb.DCBlength = ctypes.sizeof(DCB)
        if not kernel32.GetCommState(handle, ctypes.byref(dcb)):
            raise ctypes.WinError(ctypes.get_last_error(), "GetCommState 失败")
        dcb.BaudRate = baud
        # Preserve the driver's modem-line control bits (DTR/RTS) to avoid
        # unnecessarily toggling lines that may be wired to reset circuitry.
        # Set binary mode and clear parity/software/hardware flow-control bits.
        dcb.Flags = (dcb.Flags | 0x00000001) & ~0x0000034E
        dcb.ByteSize = 8
        dcb.Parity = 0
        dcb.StopBits = 0
        if not kernel32.SetCommState(handle, ctypes.byref(dcb)):
            raise ctypes.WinError(ctypes.get_last_error(), "SetCommState 失败")

        timeouts = COMMTIMEOUTS()
        timeouts.ReadIntervalTimeout = 0xFFFFFFFF
        timeouts.ReadTotalTimeoutMultiplier = 0
        timeouts.ReadTotalTimeoutConstant = 100
        if not kernel32.SetCommTimeouts(handle, ctypes.byref(timeouts)):
            raise ctypes.WinError(ctypes.get_last_error(), "SetCommTimeouts 失败")

        deadline = time.monotonic() + duration if duration > 0 else None
        buffer = ctypes.create_string_buffer(8192)
        bytes_read = wintypes.DWORD()
        print(f"串口已打开：{port}，{baud} baud，8N1；只读捕获原始字节。", flush=True)
        if deadline is None:
            print("持续捕获中，按 Ctrl+C 结束。", flush=True)
        while deadline is None or time.monotonic() < deadline:
            bytes_read.value = 0
            ok = kernel32.ReadFile(handle, buffer, len(buffer), ctypes.byref(bytes_read), None)
            if not ok:
                raise ctypes.WinError(ctypes.get_last_error(), "ReadFile 失败")
            if bytes_read.value:
                chunk = buffer.raw[: bytes_read.value]
                out_file.write(chunk)
                out_file.flush()
                digest.update(chunk)
                count += len(chunk)
        return count
    finally:
        kernel32.CloseHandle(handle)


def _pyserial_capture(port: str, baud: int, duration: float, out_file: Any, digest: Any) -> int:
    try:
        import serial  # type: ignore[import-not-found]
    except ImportError as exc:
        raise RuntimeError("非 Windows 环境捕获串口需安装 pyserial：python -m pip install pyserial") from exc

    count = 0
    deadline = time.monotonic() + duration if duration > 0 else None
    with serial.Serial(port=port, baudrate=baud, bytesize=8, parity="N", stopbits=1, timeout=0.1) as stream:
        print(f"串口已打开：{port}，{baud} baud，8N1；只读捕获原始字节。", flush=True)
        if deadline is None:
            print("持续捕获中，按 Ctrl+C 结束。", flush=True)
        while deadline is None or time.monotonic() < deadline:
            chunk = stream.read(8192)
            if chunk:
                out_file.write(chunk)
                out_file.flush()
                digest.update(chunk)
                count += len(chunk)
    return count


def capture_serial(args: argparse.Namespace) -> int:
    output = Path(args.output).expanduser()
    output.parent.mkdir(parents=True, exist_ok=True)
    started = utc_now()
    digest = hashlib.sha256()
    count = 0
    status = "completed"
    error: str | None = None

    try:
        with output.open("wb") as out_file:
            if os.name == "nt":
                count = _win32_capture(args.port, args.baud, args.duration, out_file, digest)
            else:
                count = _pyserial_capture(args.port, args.baud, args.duration, out_file, digest)
    except KeyboardInterrupt:
        status = "stopped_by_user"
        print("\n用户中断捕获。", file=sys.stderr)
    except Exception as exc:  # keep partial capture and metadata for recovery
        status = "capture_error"
        error = str(exc)
        print(f"串口捕获失败：{error}", file=sys.stderr)

    # Re-read the closed output so interrupted/error captures report the exact
    # persisted byte count and hash, not merely bytes from a completed loop.
    if output.exists():
        digest = hashlib.sha256()
        count = 0
        with output.open("rb") as saved:
            for chunk in iter(lambda: saved.read(1024 * 1024), b""):
                digest.update(chunk)
                count += len(chunk)

    metadata = {
        "script_version": SCRIPT_VERSION,
        "host": platform.platform(),
        "port": args.port,
        "baud": args.baud,
        "format": "8N1",
        "started_at_utc": started,
        "ended_at_utc": utc_now(),
        "requested_duration_seconds": args.duration,
        "captured_bytes": count,
        "sha256": digest.hexdigest(),
        "status": status,
        "error": error,
        "note": "Raw serial bytes; no boot command was sent and no board state was changed by this script.",
    }
    meta_path = output.with_name(output.name + ".meta.json")
    meta_path.write_text(json.dumps(metadata, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    print(f"串口原始日志：{output} ({count} bytes, SHA-256 {digest.hexdigest()})")
    print(f"捕获元数据：{meta_path}")
    return 0 if status in ("completed", "stopped_by_user") else 2


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        description="从主机 UART 捕获原始启动日志，或离线筛查 Linux 6.18 启动证据。"
    )
    sub = parser.add_subparsers(dest="command", required=True)

    capture = sub.add_parser("capture", help="只读捕获主机串口原始字节")
    capture.add_argument("--port", required=True, help="Windows COM 口，例如 COM7")
    capture.add_argument("--baud", type=int, default=115200, help="波特率；默认 115200")
    capture.add_argument(
        "--duration",
        type=float,
        default=180,
        help="捕获秒数；设为 0 表示持续捕获直到 Ctrl+C（默认 180）",
    )
    capture.add_argument("--output", required=True, help="原始串口日志输出路径")
    capture.set_defaults(func=capture_serial)

    scan = sub.add_parser("scan", help="扫描日志文件或目录")
    scan.add_argument("paths", nargs="+", help="文件或目录；目录默认只扫描常见日志扩展名")
    scan.add_argument("--all-files", action="store_true", help="递归目录时不按扩展名筛选")
    scan.add_argument("--max-file-mib", type=int, default=512, help="单文件读取上限 MiB（默认 512）")
    scan.add_argument("--report", help="另写结构化 JSON 报告")
    scan.set_defaults(func=scan_files)
    return parser


def main() -> int:
    parser = build_parser()
    args = parser.parse_args()
    if args.command == "capture" and (args.baud <= 0 or args.duration < 0):
        parser.error("--baud 必须大于 0，--duration 不能小于 0")
    if args.command == "scan" and args.max_file_mib <= 0:
        parser.error("--max-file-mib 必须大于 0")
    return args.func(args)


if __name__ == "__main__":
    raise SystemExit(main())
