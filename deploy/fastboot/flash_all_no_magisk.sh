#!/usr/bin/env bash
# 小米平板 5 Pro (elish) 线刷脚本：清除用户数据（无 Root / 关闭 Magisk 版）
# 用法：./flash_all_no_magisk.sh --erase-data [-s <serial>]
set -euo pipefail
BASE_DIR="$(cd "$(dirname "$0")" && pwd)"
exec env ELISH_NO_MAGISK=1 "${BASE_DIR}/flash_all.sh" "$@"
