#!/system/bin/sh
# 这里读取的是模块接口模式，不是探测结果。不要根据旧系统的持久属性跳过节点授权。
platform=/sys/bus/platform/devices/soc:fingerprint_fpc
sensor=$(cat /sys/module/elish_fpc/parameters/vendor) || exit 1
controls="power_cfg request_vreg device_prepare hw_reset irq_enable wakeup_enable fingerdown_wait"

prepare_fpc() {
    cd "$platform" || return 1
    chown system:system irq $controls && chmod 0600 irq && chmod 0200 $controls
}

prepare_goodix() {
    chown system:system /dev/goodix_fp && chmod 0600 /dev/goodix_fp
}

# 等待 sysfs 属性组及 ueventd 创建设备节点。统一镜像中，两个接口由
# 原厂 HAL 依次判断；任何一方确实缺席时，也不能连带禁用另一方。
attempt=0
while [ "$attempt" -lt 60 ]; do
    case "$sensor" in
        fpc) [ -e "$platform/fingerdown_wait" ] && break ;;
        goodix) [ -c /dev/goodix_fp ] && break ;;
        none) [ -e "$platform/fingerdown_wait" ] && [ -c /dev/goodix_fp ] && break ;;
        *) exit 1 ;;
    esac
    sleep 0.05
    attempt=$((attempt + 1))
done

# 两个接口独立授权。一个节点权限设置失败不能让已就绪的另一厂失去启动机会。
ready=0
if [ "$sensor" != goodix ] && [ -e "$platform/fingerdown_wait" ]; then
    if prepare_fpc; then
        ready=1
    else
        echo 'elish_fp_setup: FPC permission setup failed' > /dev/kmsg
    fi
fi
if [ "$sensor" != fpc ] && [ -c /dev/goodix_fp ]; then
    if prepare_goodix; then
        ready=1
    else
        echo 'elish_fp_setup: Goodix permission setup failed' > /dev/kmsg
    fi
fi
if [ "$ready" = 0 ]; then
    echo "elish_fp_setup: no ready fingerprint interface ($sensor)" > /dev/kmsg
    exit 1
fi
start vendor.fps_hal
