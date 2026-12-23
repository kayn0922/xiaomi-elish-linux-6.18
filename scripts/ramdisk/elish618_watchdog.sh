#!/system/bin/sh
logk() { echo "elish618_wdog: $*" > /dev/kmsg 2>/dev/null; }

case "$(uname -r)" in
  6.*) ;;
  *) exit 0 ;;
esac

is_usb_configured() {
  for st in /sys/class/udc/*/state; do
    if [ -f "$st" ] && [ "$(cat "$st" 2>/dev/null)" = "configured" ]; then
      return 0
    fi
  done
  return 1
}

has_usb_power() {
  [ "$(cat /sys/class/power_supply/usb/online 2>/dev/null)" = "1" ]
}

exit_if_boot_completed() {
  if [ "$(getprop sys.boot_completed 2>/dev/null)" = "1" ]; then
    logk "sys.boot_completed=1 confirmed; exiting boot-only USB failsafe watchdog so unplugged tablet use never reboots"
    exit 0
  fi
}

logk "started boot-only USB watchdog"
while ! is_usb_configured; do
  # 清数据后的首启可超过 90 秒。未曾建立数据连接时，不能依据 USB 判断开机失败。
  exit_if_boot_completed
  sleep 2
done
logk "USB data link established during boot"

lost=0
while true; do
  sleep 3
  exit_if_boot_completed
  # 拔线后关闭本次保护，即使随后改插充电器也不因 USB 数据缺失重启。
  if ! has_usb_power; then
    while ! is_usb_configured; do
      exit_if_boot_completed
      sleep 2
    done
    lost=0
  elif [ -f /dev/elish618_wdog_pause ] || is_usb_configured; then
    lost=0
  else
    lost=$((lost + 3))
    if [ $lost -ge 60 ]; then
      # 主机睡眠、切换 USB 功能、慢速首次启动都可能持续供电而没有数据。
      # 无法据此判定 Android 卡死，更不能强制重启或绕过文件系统卸载。
      logk "USB unconfigured for ${lost}s before boot completed; leaving boot in progress"
      exit 0
    fi
  fi
done
