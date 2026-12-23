#!/usr/bin/env bash
# 小米平板 5 Pro (elish) HyperOS 4 (OS4.0.6.0) + Linux 6.18.32 线刷脚本（清除用户数据）
# 使用 Bash 从命令行运行：
#   ./flash_all.sh --erase-data [-s <serial>] [--no-magisk]
set -euo pipefail

if [ "${1:-}" != "--erase-data" ]; then
  echo '已停止，未刷写。此脚本会清空所有用户数据，必须先备份，并显式传入 --erase-data。' >&2
  exit 1
fi
shift

BASE_DIR="$(cd "$(dirname "$0")" && pwd)"
if [ ! -s "${BASE_DIR}/images/metadata.img" ]; then
  echo '已停止，清空安装所需的 metadata.img 缺失或为空。' >&2
  exit 1
fi
serial=''

while [ $# -gt 0 ]; do
  case "$1" in
    --no-magisk)
      export ELISH_NO_MAGISK=1
      shift
      ;;
    -s)
      [[ -z "$serial" && -n "${2:-}" ]] || { echo '只能指定一次 -s <serial>。' >&2; exit 1; }
      serial=$2
      shift 2
      ;;
    *)
      echo '清空入口只接受 -s <serial> 和 --no-magisk。' >&2
      exit 1
      ;;
  esac
done

# 从校验到最后一次重启都固定同一个目标，拔插不能改变清空对象。
devices=$(fastboot devices | awk '$2=="fastboot" {print $1}')
serial=${serial:-${ANDROID_SERIAL:-$devices}}
if ! [[ "$serial" =~ ^[a-zA-Z0-9][a-zA-Z0-9_-]*$ && "$serial" != unknown ]] || ! grep -Fxq "$serial" <<< "$devices"; then
  echo '请连接唯一的 Fastboot 设备或用 -s 指定已连接设备的序列号。' >&2
  exit 1
fi
FB_ONLY_ARGS=(-s "$serial")
ELISH_CLEAN_INSTALL=1 "${BASE_DIR}/flash_all_except_storage.sh" --erase-data "${FB_ONLY_ARGS[@]}"

# 清空只在明确选择此入口后进行。由 Fastboot 根据实际分区大小生成 F2FS，
# 不再让每次开机的 init 根据少量空白块猜测是否允许格式化。
fastboot ${FB_ONLY_ARGS[@]+"${FB_ONLY_ARGS[@]}"} erase userdata || { echo "Erase userdata error"; exit 1; }
fastboot ${FB_ONLY_ARGS[@]+"${FB_ONLY_ARGS[@]}"} format:f2fs userdata || { echo "Format userdata error"; exit 1; }

fastboot ${FB_ONLY_ARGS[@]+"${FB_ONLY_ARGS[@]}"} flash metadata "${BASE_DIR}/images/metadata.img" || { echo "Flash metadata error"; exit 1; }

fastboot ${FB_ONLY_ARGS[@]+"${FB_ONLY_ARGS[@]}"} set_active a || fastboot ${FB_ONLY_ARGS[@]+"${FB_ONLY_ARGS[@]}"} --set-active=a || { echo "Set active slot a error"; exit 1; }
fastboot ${FB_ONLY_ARGS[@]+"${FB_ONLY_ARGS[@]}"} continue || fastboot ${FB_ONLY_ARGS[@]+"${FB_ONLY_ARGS[@]}"} reboot || { echo "Reboot error"; exit 1; }
