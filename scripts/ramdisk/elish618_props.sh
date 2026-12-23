#!/system/bin/sh
logk() { echo "elish618_props: $*" > /dev/kmsg 2>/dev/null; }

case "$(uname -r)" in
  6.*) ;;
  *) exit 0 ;;
esac

echo 0 > /sys/fs/selinux/enforce 2>/dev/null || setenforce 0 2>/dev/null || true

# 从原厂充电界面长按电源键进入 late-init 时，还原可动态枚举的设备类。
if [ "$(getprop ro.bootmode)" = charger ]; then
  if [ -d /dev/elish618_ov/charger-backlight ] && mountpoint -q /sys/class/backlight; then
    umount /sys/class/backlight || logk "charger backlight restore failed"
  fi
fi

# 阻断 flags_health_check 因 4.19 残余服务退出卸载非 bootstrap APEX 或触发回滚重启
if [ -f /system/bin/flags_health_check ] && [ -x /dev/elish618_ov/noop.sh ] && ! mount | grep -q " /system/bin/flags_health_check "; then
  mount -o bind /dev/elish618_ov/noop.sh /system/bin/flags_health_check 2>/dev/kmsg && \
    logk "bind-mounted noop.sh onto /system/bin/flags_health_check"
fi

# 在 on fs 完成 overlay 挂载之后、zygote/bootanim 启动之前：
# 屏蔽纯 Wi-Fi 平板上因缺少蜂窝调制解调器而以 2Hz 崩溃重启抢占锁的 TeleService / HyperPhone；
# 将全部澎湃横屏开机动画等比缩放为 1600x2400 内存副本并覆盖挂载。
if [ "$1" = "--post-fs" ]; then
  # SystemConfig 会合并 system_ext 的 GSM 和 IMS 声明。只在 Wi-Fi 版、
  # PackageManager 扫描前覆盖能力表；不修改机型、设备名或应用数据。
  gsm_features=/system_ext/etc/permissions/android.hardware.telephony.gsm.xml
  if [ "$(getprop ro.product.device)" = elish ] && [ "$(getprop ro.radio.noril)" = true ] &&
     [ -f "$gsm_features" ]; then
    wifi_features=/dev/elish618_ov/elish618_wifi_only.xml
    if cp /debug_ramdisk/elish618_wifi_only.xml "$wifi_features" &&
       chmod 0644 "$wifi_features" && chcon u:object_r:system_file:s0 "$wifi_features" &&
       mount -o bind "$wifi_features" "$gsm_features" 2>/dev/kmsg; then
      logk "registered Wi-Fi-only feature set"
    else
      logk "failed to apply Wi-Fi-only feature set"
    fi
  fi
  # piano 的 Lyra 声明 multiArch，却只提供 arm64 的 JNI。elish 同时支持
  # 32/64 位，包管理器跳过该 APK，连带蓝牙扩展无法解析 MIUI 的 BLE 父类。
  # 在包扫描前直接注册原厂 APK 的共享库，保留类加载器按 ABI 查找 JNI 的路径。
  lyra=/product/app/LyraSdkSpp/LyraSdkSpp.apk
  miui_system=/system_ext/app/miuisystem/miuisystem.apk
  miui_libs=/system_ext/etc/permissions/platform-miui.xml
  libs_override=/dev/elish618_ov/platform-miui.xml
  if [ -n "$(getprop ro.product.cpu.abilist32)" ] && [ -s "$lyra" ] &&
     [ -s "$miui_system" ] && [ -s "$miui_libs" ] &&
     ! grep -q 'name="continuity_sdk_app"' "$miui_libs"; then
    lyra_files=$(unzip -l "$lyra" 2>/dev/null)
    if printf '%s\n' "$lyra_files" | grep -q 'lib/arm64-v8a/libmicontinuity_sdk.so' &&
       ! printf '%s\n' "$lyra_files" | grep -q 'lib/armeabi-v7a/'; then
      if awk -v lyra="$lyra" -v miui="$miui_system" '
        /^[[:space:]]*<\/permissions>/ {
          print "    <library name=\"elish.miui.ble\" file=\"" miui "\" />"
          print "    <library name=\"continuity_sdk_app\" file=\"" lyra "\" dependency=\"elish.miui.ble\" />"
          added++
        }
        { print }
        END { if (added != 1) exit 1 }
      ' "$miui_libs" > "$libs_override" && chmod 0644 "$libs_override" &&
         chcon u:object_r:system_file:s0 "$libs_override" &&
         mount -o bind "$libs_override" "$miui_libs" 2>/dev/kmsg; then
        logk "registered continuity_sdk_app with the MIUI BLE dependency"
      else
        logk "failed to register continuity_sdk_app"
      fi
    fi
  fi
  mkdir -p /dev/elish618_ov/empty_dir
  chmod 0755 /dev/elish618_ov/empty_dir
  for td in /system/priv-app/TeleService /system_ext/priv-app/HyperPhone /product/app/AICR /product/priv-app/AICR /system_ext/app/AICR /system_ext/priv-app/AICR; do
    if [ -d "$td" ] && ! mount | grep -q " $td "; then
      mount -o bind /dev/elish618_ov/empty_dir "$td" 2>/dev/kmsg && \
        logk "masked Wi-Fi-only crash-loop telephony dir $td" || true
    fi
  done
  if [ -x /debug_ramdisk/elish618_gpumem_bpf ]; then
    mkdir -p /dev/elish618_ov/ba
    chmod 0755 /dev/elish618_ov/ba
    idx_ba=0
    for zf in /product/media/bootanimation*.zip /system/media/bootanimation*.zip; do
      if [ -f "$zf" ]; then
        idx_ba=$((idx_ba + 1))
        out_zf="/dev/elish618_ov/ba/ba_${idx_ba}.zip"
        if /debug_ramdisk/elish618_gpumem_bpf --patch-bootanim "$zf" "$out_zf" 2>/dev/null; then
          mount -o bind "$out_zf" "$zf" 2>/dev/kmsg || true
        fi
      fi
    done
    logk "patched and bind-mounted 1600x2400 bootanimation zips on post-fs (count=$idx_ba)"
    if [ -f /system_ext/framework/miui-wifi-service.jar ] && \
       /debug_ramdisk/elish618_gpumem_bpf --patch-wifi-jar /system_ext/framework/miui-wifi-service.jar /dev/elish618_ov/miui-wifi-service.jar 2>/dev/kmsg; then
      chmod 0644 /dev/elish618_ov/miui-wifi-service.jar
      chcon u:object_r:system_file:s0 /dev/elish618_ov/miui-wifi-service.jar 2>/dev/null || true
      mount -o bind /dev/elish618_ov/miui-wifi-service.jar /system_ext/framework/miui-wifi-service.jar 2>/dev/kmsg || true
      if [ -d /system_ext/framework/oat/arm64 ]; then
        mkdir -p /dev/elish618_ov/wifi_oat_u /dev/elish618_ov/wifi_oat_w
        chmod 0755 /dev/elish618_ov/wifi_oat_u /dev/elish618_ov/wifi_oat_w
        if mount -t overlay overlay -o lowerdir=/system_ext/framework/oat/arm64,upperdir=/dev/elish618_ov/wifi_oat_u,workdir=/dev/elish618_ov/wifi_oat_w /system_ext/framework/oat/arm64 2>/dev/kmsg; then
          chmod 0755 /system_ext/framework/oat/arm64
          rm -f /system_ext/framework/oat/arm64/miui-wifi-service* 2>/dev/null || true
        fi
      fi
      logk "patched and bind-mounted miui-wifi-service.jar (P2P GO null-mac fix)"
    fi
  fi
fi

# Composer3 完成早期亮屏后才写入背光，避免面板复位前闪屏。
if [ "$(getprop sys.boot_completed 2>/dev/null)" != "1" ] && [ -f /dev/elish618_drm_ready ]; then
  for bl in /sys/class/backlight/*; do
    [ -f "$bl/bl_power" ] && echo 0 > "$bl/bl_power" 2>/dev/null || true
    [ -f "$bl/brightness" ] && echo 1350 > "$bl/brightness" 2>/dev/null || true
  done
fi

if [ -x /debug_ramdisk/resetprop ]; then
  # 只在本次启动调整小米 lmkd 的批量清理命令。默认会连续清掉最多 50 个
  # 缓存进程，包括设置和桌面小组件。内存不足时仍按原有水位回收。
  /debug_ramdisk/resetprop -n persist.sys.mmms.clean.cached.process.limit 0
  # 6.18 没有小米 SmartCache，避免原厂 init 为它关闭多代 LRU。
  /debug_ramdisk/resetprop -n persist.sys.stability.SmartCacheEnable false
  # elish 后台组只有 CPU 0–2，保留一个小核供其他后台服务使用。
  /debug_ramdisk/resetprop dalvik.vm.background-dex2oat-threads 2
  . /debug_ramdisk/elish618_common.sh
  if [ -f /debug_ramdisk/ashmem_linux.ko ] && [ ! -e /dev/ashmem ]; then
    insmod /debug_ramdisk/ashmem_linux.ko 2>/dev/kmsg && logk "loaded ashmem_linux.ko (/dev/ashmem)" || logk "insmod ashmem_linux.ko failed"
    chmod 0666 /dev/ashmem 2>/dev/null || true
  fi
  elish_memory_props
  /debug_ramdisk/resetprop persist.sys.enable_rescue false 2>/dev/null || true
  /debug_ramdisk/resetprop persist.device_config.configuration.disable_rescue_party true 2>/dev/null || true
  # 蓝牙音频强制走 AOSP 软件编码 (android.hardware.bluetooth.audio@2.0)，避免调用已剥离的高通 4.19 offload HAL
  /debug_ramdisk/resetprop persist.bluetooth.a2dp_offload.disabled true 2>/dev/null || true
  /debug_ramdisk/resetprop ro.bluetooth.a2dp_offload.supported false 2>/dev/null || true
  logk "early-fs resetprop done (egl=$(getprop ro.hardware.egl) re=$(getprop debug.renderengine.backend) usb=$(getprop persist.sys.usb.config))"
fi
