#!/usr/bin/env bash
# 小米平板 5 Pro (elish) HyperOS 4 (OS4.0.6.0) + Linux 6.18.32 线刷脚本（保留用户数据）
# 使用 Bash 从命令行运行：
#   ./flash_all_except_storage.sh --keep-data -s <serial> [--no-magisk]
set -euo pipefail

BASE_DIR="$(cd "$(dirname "$0")" && pwd)"
IMG_DIR="${BASE_DIR}/images"

NO_MAGISK="${ELISH_NO_MAGISK:-0}"
FB_ARGS=()
KEEP_DATA=0
CLEAN=0
# 仅清空入口会传入两个确认条件；继承的环境变量本身不是用户授权。
if [ "${ELISH_CLEAN_INSTALL:-0}" = 1 ] && [ "${1:-}" = --erase-data ]; then
  CLEAN=1
  shift
fi

while [ $# -gt 0 ]; do
  case "$1" in
    --keep-data|--from-v3)
      KEEP_DATA=1
      shift
      ;;
    -s)
      [[ ${#FB_ARGS[@]} -eq 0 && "${2:-}" =~ ^[a-zA-Z0-9][a-zA-Z0-9_-]*$ && "$2" != unknown ]] || { echo '请指定唯一有效的 USB 序列号。' >&2; exit 1; }
      FB_ARGS=(-s "$2")
      shift 2
      ;;
    --no-magisk)
      NO_MAGISK="1"
      shift
      ;;
    *)
      echo '已停止。屏幕与指纹自动识别，仅支持 --keep-data、-s <serial> 和 --no-magisk。' >&2
      exit 1
      ;;
  esac
done

# Fastboot 不能识别旧密钥的签发服务。保留数据必须由机主明确确认升级来源。
if [ "$KEEP_DATA" = 1 ] && [ "$CLEAN" = 1 ]; then
  echo '保数据参数不能用于清空脚本。已停止，未刷写。' >&2
  exit 1
fi
if [ "$KEEP_DATA" != 1 ] && [ "$CLEAN" != 1 ]; then
  echo '已停止，未刷写。请在原系统解锁并备份，核对 README.md 后加 --keep-data。' >&2
  exit 1
fi

# 先核对整个刷写集合，再让平板退出正常系统。
BOOT_IMG="${IMG_DIR}/boot.img"
if [ "$NO_MAGISK" = 1 ]; then BOOT_IMG="${IMG_DIR}/boot_noroot.img"; fi
DTBO_IMG="${IMG_DIR}/dtbo.img"
VBOOT_IMG="${IMG_DIR}/vendor_boot.img"
VBMETA_IMG="${IMG_DIR}/vbmeta.img"
VBMETA_SYS_IMG="${IMG_DIR}/vbmeta_system.img"
SUPER_IMG="${IMG_DIR}/super.img"
for req_file in "$VBMETA_IMG" "$VBMETA_SYS_IMG" "$BOOT_IMG" "$VBOOT_IMG" "$DTBO_IMG" "$SUPER_IMG"; do
  [ -s "$req_file" ] || { echo "镜像缺失或为空：$req_file" >&2; exit 1; }
done

if [ "$KEEP_DATA" = 1 ]; then
  # Fastboot 看不到运行中的认证服务。先在原系统检查，再按同一个 USB 序列号进入引导程序。
  [ -s "$BASE_DIR/check-upgrade.sh" ] || exit 1
  command -v fastboot >/dev/null || exit 1
  serial=$(adb ${FB_ARGS[@]+"${FB_ARGS[@]}"} get-serialno)
  [[ "$serial" =~ ^[a-zA-Z0-9][a-zA-Z0-9_-]*$ && "$serial" != unknown && "$serial" = "${FB_ARGS[1]:-${ANDROID_SERIAL:-$serial}}" ]] || { echo '请使用 USB 数据线连接指定的原系统。' >&2; exit 1; }
  FB_ARGS=(-s "$serial")
  result=$(adb "${FB_ARGS[@]}" shell -T sh < "$BASE_DIR/check-upgrade.sh") || exit 1
  printf '%s\n' "$result"
  if [ "${result##*$'\n'}" != ELISH_KEEP_DATA_CHECK_OK ]; then
    echo '升级检查未完整执行，已停止，未重启或刷写。' >&2
    exit 1
  fi
  adb "${FB_ARGS[@]}" reboot bootloader
  # getvar 遇到驱动未安装或设备未枚举时会无限等待，不改选其他设备。
  for ((attempt=0; attempt<60; attempt++)); do
    if fastboot devices | awk -v target="$serial" '$1==target && $2=="fastboot" {found=1} END {exit !found}'; then
      break
    fi
    sleep 1
  done
  if [ "$attempt" -eq 60 ]; then
    echo '未找到原设备的 Fastboot 接口，尚未刷写。请检查线缆和驱动，长按电源键返回原系统。' >&2
    exit 1
  fi
fi

[ "${#FB_ARGS[@]}" -eq 2 ] || exit 1

# 1. 严格核对机型代号为 elish
PRODUCT_OUT="$(fastboot "${FB_ARGS[@]}" getvar product 2>&1)"
if ! printf '%s\n' "${PRODUCT_OUT}" | grep -q '^product: *elish$'; then
  echo "Missmatching image and device (expected product: elish)" >&2
  printf '%s\n' "${PRODUCT_OUT}" >&2
  exit 1
fi

# 当前兼容档案仅 A 组有完整的逻辑分区。
if ! fastboot ${FB_ARGS[@]+"${FB_ARGS[@]}"} getvar unlocked 2>&1 | grep '^unlocked: *yes$' >/dev/null; then
  echo '已停止，未刷写。无法确认 Bootloader 已解锁。' >&2
  exit 1
fi
if [ "$KEEP_DATA" = 1 ] && ! fastboot ${FB_ARGS[@]+"${FB_ARGS[@]}"} getvar current-slot 2>&1 | grep '^current-slot: *a$' >/dev/null; then
  echo '已停止，未刷写。无法确认当前为 A 槽，请核对来源，不要手动切槽。' >&2
  exit 1
fi

# 清空入口必须在写入任何分区前确认 Fastboot 能生成 F2FS。
if [ "$CLEAN" = 1 ]; then
  if [ ! -x "$(dirname "$(command -v fastboot)")/make_f2fs" ]; then
    echo '已停止，清空安装需要包含 make_f2fs 的完整 Android SDK Platform-Tools。' >&2
    exit 1
  fi
  for field in partition-type:userdata partition-size:userdata; do
    fastboot ${FB_ARGS[@]+"${FB_ARGS[@]}"} getvar "$field" 2>&1 | grep "^$field: *[^ ]" >/dev/null || {
      echo "已停止，无法确认 $field。" >&2
      exit 1
    }
  done
fi

echo "==> Target verified: elish | Linux 6.18.32 (${BOOT_IMG##*/}, ${VBOOT_IMG##*/}, ${DTBO_IMG##*/})"

# 3. 刷入关闭校验与 dm-verity 的 vbmeta / vbmeta_system (flags=0x00000003)
fastboot ${FB_ARGS[@]+"${FB_ARGS[@]}"} flash vbmeta_a "${VBMETA_IMG}" || { echo "Flash vbmeta_a error"; exit 1; }
fastboot ${FB_ARGS[@]+"${FB_ARGS[@]}"} flash vbmeta_b "${VBMETA_IMG}" || { echo "Flash vbmeta_b error"; exit 1; }
fastboot ${FB_ARGS[@]+"${FB_ARGS[@]}"} flash vbmeta_system_a "${VBMETA_SYS_IMG}" || { echo "Flash vbmeta_system_a error"; exit 1; }
fastboot ${FB_ARGS[@]+"${FB_ARGS[@]}"} flash vbmeta_system_b "${VBMETA_SYS_IMG}" || { echo "Flash vbmeta_system_b error"; exit 1; }

# 4. 刷入 Linux 6.18.32 内核启动链 (dtbo_a -> vendor_boot_a -> boot_a)
fastboot ${FB_ARGS[@]+"${FB_ARGS[@]}"} flash dtbo_a "${DTBO_IMG}" || { echo "Flash dtbo_a error"; exit 1; }
fastboot ${FB_ARGS[@]+"${FB_ARGS[@]}"} flash vendor_boot_a "${VBOOT_IMG}" || { echo "Flash vendor_boot_a error"; exit 1; }
fastboot ${FB_ARGS[@]+"${FB_ARGS[@]}"} flash boot_a "${BOOT_IMG}" || { echo "Flash boot_a error"; exit 1; }

# 5. 刷入动态分区容器 super
fastboot ${FB_ARGS[@]+"${FB_ARGS[@]}"} flash super "${SUPER_IMG}" || { echo "Flash super error"; exit 1; }

# 6. 激活 A 槽并复位启动重试计数
fastboot ${FB_ARGS[@]+"${FB_ARGS[@]}"} set_active a || fastboot ${FB_ARGS[@]+"${FB_ARGS[@]}"} --set-active=a || { echo "Set active slot a error"; exit 1; }

if [ "$CLEAN" = 0 ]; then
  fastboot ${FB_ARGS[@]+"${FB_ARGS[@]}"} continue || fastboot ${FB_ARGS[@]+"${FB_ARGS[@]}"} reboot || { echo "Reboot error"; exit 1; }
fi
