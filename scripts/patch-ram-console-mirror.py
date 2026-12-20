#!/usr/bin/env python3
"""Mirror pstore console output into the pmsg (mprz) zone.

Why: on enuma the 6.18 kernel boots far enough to fill the ramoops console
zone, but the device reboots back to the 4.19 stock kernel before userspace
can be reached. The 4.19 kernel then overwrites the console zone, so its
6.18 text is lost. The pmsg zone is only ever written by userspace via
/dev/pmsg0, so 4.19 does not clobber it at boot -- but 6.18 userspace never
runs, so nothing is written there either.

This patch makes every pstore console write also append to the pmsg zone.
Result: the last ~2 MiB of 6.18 printk output survives in the pmsg zone and
is exported by the 4.19 kernel as /sys/fs/pstore/pmsg-ramoops-0.

Scoped to CONFIG_PSTORE_CONSOLE + CONFIG_PSTORE_PMSG (both enabled in the
enuma fragment) and guarded by cxt->mprz, so kernels without a pmsg zone are
unaffected. Idempotent: re-running leaves the source unchanged.
"""
import argparse
import sys
from pathlib import Path

OLD = """\tif (record->type == PSTORE_TYPE_CONSOLE) {
\t\tif (!cxt->cprz)
\t\t\treturn -ENOMEM;
\t\tpersistent_ram_write(cxt->cprz, record->buf, record->size);
\t\treturn 0;
\t} else if (record->type == PSTORE_TYPE_FTRACE) {"""

NEW = """\tif (record->type == PSTORE_TYPE_CONSOLE) {
\t\tif (!cxt->cprz)
\t\t\treturn -ENOMEM;
\t\tpersistent_ram_write(cxt->cprz, record->buf, record->size);
\t\t/* enuma: mirror console into the pmsg zone so the 4.19 stock
\t\t * kernel can read back 6.18 printk output after a reboot.
\t\t * The pmsg zone is not touched by 4.19 at boot time.
\t\t */
\t\tif (cxt->mprz)
\t\t\tpersistent_ram_write(cxt->mprz, record->buf, record->size);
\t\treturn 0;
\t} else if (record->type == PSTORE_TYPE_FTRACE) {"""

MARK = "enuma: mirror console into the pmsg zone"


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--src", required=True, help="path to fs/pstore/ram.c")
    args = ap.parse_args()
    p = Path(args.src)
    if not p.is_file():
        print(f"error: not a file: {p}", file=sys.stderr)
        return 1
    text = p.read_text(encoding="utf-8")

    if MARK in text:
        print("[patch-ram] already applied; no change")
        return 0

    count = text.count(OLD)
    if count != 1:
        print(f"error: expected exactly 1 console-branch anchor, found {count}",
              file=sys.stderr)
        return 1

    out = text.replace(OLD, NEW, 1)
    p.write_text(out, encoding="utf-8")
    print(f"[patch-ram] applied console->pmsg mirror to {p}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
