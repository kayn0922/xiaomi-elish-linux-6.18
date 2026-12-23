#!/system/bin/sh
# DWC3 切到主机时会移除 UDC。未插线时 Type-C 也可能报告 host，
# 所以只在实际出现 xHCI 且设备控制器已消失时处理。
udc=/sys/class/udc/a600000.dwc3
# DWC3 先注销 gadget，软复位等待 100 ms 后才注册 xHCI。FunctionFS
# 可能在此窗口就绪；只在两个控制器都不存在时短暂等待，UDC 回来即退出。
for attempt in 0 1 2 3 4 5; do
    [ ! -d "$udc" ] || exit 0
    set -- /sys/devices/platform/soc/a6f8800.usb/a600000.dwc3/xhci-hcd.*.auto
    [ ! -d "$1" ] || break
    [ "$attempt" -lt 5 ] || exit 0
    sleep 0.1
done

# 交给 init.usb.configfs.rc 拆除 FunctionFS 绑定。只停 adbd 会留下旧的
# gadget 配置，重新接电脑时绑定失败。只处理纯有线调试，不碰 MTP 和无线调试。
[ "$(getprop sys.usb.config)" = adb ] || exit 0
[ "$(getprop persist.adb.tls_server.enable)" = 0 ] || exit 0
[ "$(getprop persist.sys.usb.config)" = adb ] || exit 0
[ -d "$1" ] && [ ! -d "$udc" ] || exit 0
setprop sys.usb.config none || exit 1

# 仅在 OTG 会话内等待，恢复前尊重用户在设置中做的变更。
while [ ! -d "$udc" ]; do
    sleep 0.5
done
[ "$(getprop sys.usb.config)" = none ] || exit 0
[ "$(getprop persist.sys.usb.config)" = adb ] || exit 0
[ "$(settings get global adb_enabled)" = 1 ] || exit 0
setprop sys.usb.config adb
