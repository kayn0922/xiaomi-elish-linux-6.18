#!/system/bin/sh
logk() { echo "elish618_early: $*" > /dev/kmsg 2>/dev/null; }

case "$(uname -r)" in
  6.*) ;;
  *) exit 0 ;;
esac

echo 0 > /sys/fs/selinux/enforce 2>/dev/null || setenforce 0 2>/dev/null || true

# 挂载 tracefs 供 SurfaceFlinger / libhwui / SystemUI 帧调度无锁打点，消除打开失败的系统调用开销
mkdir -p /sys/kernel/tracing 2>/dev/null || true
if ! mount | grep -q " /sys/kernel/tracing "; then
  mount -t tracefs tracefs /sys/kernel/tracing 2>/dev/null || true
fi
chmod 0755 /sys/kernel/tracing 2>/dev/null || true
chmod 0666 /sys/kernel/tracing/trace_marker 2>/dev/null || true

boot_mode=$(getprop ro.bootmode)
# Android 17 的默认 PATH 未包含 Magisk 实际部署的目录，Root 版在 zygote 启动前补齐。
if [ ! -f /debug_ramdisk/elish618_noroot.sh ] && [ -x /debug_ramdisk/su ]; then
  setprop ro.elish618.magisk_base_path "$PATH" 2>/dev/kmsg || true
fi

# ADB、FunctionFS 和控制器由系统 init.usb.configfs.rc 与原厂 USB 脚本统一管理。

# 在 early-init 即刻加载主线 /dev/ashmem 模块，确保 zygote / Chromium / WebView 渲染器启动前原生共享内存就绪
if [ -f /debug_ramdisk/ashmem_linux.ko ] && [ ! -e /dev/ashmem ]; then
  insmod /debug_ramdisk/ashmem_linux.ko 2>/dev/kmsg && logk "loaded ashmem_linux.ko (/dev/ashmem)" || logk "insmod ashmem_linux.ko failed"
  chmod 0666 /dev/ashmem 2>/dev/null || true
fi

# 按启动镜像中实际选择的凭据服务覆盖主清单。
if [ -f /debug_ramdisk/vendor_manifest_618.xml ] && [ -f /vendor/etc/vintf/manifest.xml ]; then
  if mount -o bind /debug_ramdisk/vendor_manifest_618.xml /vendor/etc/vintf/manifest.xml 2>/dev/kmsg; then
    logk "bind-mounted vendor HAL manifest"
  fi
fi

# 图形栈 VINTF 清单覆盖（声明原生 AIMapper V5 + AIDL IAllocator V2 + AIDL IComposer3 V3）
if [ -f /debug_ramdisk/vintf_mapper5_618.xml ] && [ -f /vendor/etc/vintf/manifest/android.hardware.graphics.mapper-impl-qti-display.xml ]; then
  mount -o bind /debug_ramdisk/vintf_mapper5_618.xml /vendor/etc/vintf/manifest/android.hardware.graphics.mapper-impl-qti-display.xml 2>/dev/kmsg && \
    logk "bind-mounted native AIMapper V5 (elish618) manifest"
fi
if [ -f /debug_ramdisk/vintf_allocator_618.xml ] && [ -f /vendor/etc/vintf/manifest/vendor.qti.hardware.display.allocator-service.xml ]; then
  mount -o bind /debug_ramdisk/vintf_allocator_618.xml /vendor/etc/vintf/manifest/vendor.qti.hardware.display.allocator-service.xml 2>/dev/kmsg && \
    logk "bind-mounted AIDL IAllocator V2 manifest"
fi
if [ -f /debug_ramdisk/vintf_composer3_618.xml ] && [ -f /vendor/etc/vintf/manifest/vendor.qti.hardware.display.composer-service.xml ]; then
  mount -o bind /debug_ramdisk/vintf_composer3_618.xml /vendor/etc/vintf/manifest/vendor.qti.hardware.display.composer-service.xml 2>/dev/kmsg && \
    logk "bind-mounted AIDL IComposer3 V3 manifest"
fi

# 图形 HAL 二进制覆盖（兼容任何按原厂路径拉起的触发器）
if [ -x /debug_ramdisk/elish618_allocator ] && [ -f /vendor/bin/hw/vendor.qti.hardware.display.allocator-service ]; then
  mount -o bind /debug_ramdisk/elish618_allocator /vendor/bin/hw/vendor.qti.hardware.display.allocator-service 2>/dev/kmsg && \
    logk "bind-mounted elish618_allocator"
fi
if [ -x /debug_ramdisk/elish618_composer3 ] && [ -f /vendor/bin/hw/vendor.qti.hardware.display.composer-service ]; then
  mount -o bind /debug_ramdisk/elish618_composer3 /vendor/bin/hw/vendor.qti.hardware.display.composer-service 2>/dev/kmsg && \
    logk "bind-mounted elish618_composer3"
fi

# 通过内存 overlayfs 将 Turnip Vulkan 与 32/64 位 mapper.elish618.so 注入 /vendor/lib[64]/hw
# 注意：early-init 下 umask=0077，必须显式 chmod 0755 否则非 root 进程 (uid=1000) 无法遍历目录
umask 022
mkdir -p /dev/elish618_ov
# K81A 的启动、返回、滑动和拖动仍请求 4.19 的 sched_boost。只替换已核对的原厂表。
# 拖动与惯性滑动是不同提示；拖动原本没有超时，增加上限避免应用异常退出后保持提示。
perf_config=/vendor/etc/perf/perfboostsconfig.xml
perf_overlay=/dev/elish618_ov/perfboostsconfig.xml
if [ ! -e /proc/sys/kernel/sched_boost ] &&
   [ "$(sha256sum "$perf_config" | cut -d' ' -f1)" = abe9dab1f421553dda6e95db07b377127aacdcc4664f017065a36e07aa0d95a6 ]; then
  if sed -E '/Id="0x0000108[12]" Type="1" Enable="true" .*Target="kona"/,/\/>/s/0x40C00000, 0x1,/0x40CAC000, 30,/g;
              /Id="0x0000108[07]" Type="[124]" Enable="true" .*Target="kona" Fps=/,/\/>/ {
                s/Timeout="0"/Timeout="1500"/
                s/0x40C00000, (0x)?2,/0x40CAC000, 30,/g
              }' \
       "$perf_config" > "$perf_overlay" &&
     [ "$(grep -c '0x40CAC000, 30,' "$perf_overlay")" = 18 ] &&
     chcon u:object_r:vendor_configs_file:s0 "$perf_overlay" &&
     mount -o bind "$perf_overlay" "$perf_config"; then
    logk "using scoped top-app uclamp hints for launch, resume and scrolling"
  else
    logk "perf hint overlay unavailable, retaining vendor configuration"
  fi
fi
if /system/bin/sh /debug_ramdisk/elish618_mediadrm.sh 2>/dev/kmsg; then
  logk "MediaDrm: using declared factories and stock HIDL fallback"
else
  logk "MediaDrm: version or mount mismatch; retaining system libraries"
fi
mount -t tmpfs -o mode=0755 tmpfs /dev/elish618_ov 2>/dev/kmsg || true
mkdir -p /dev/elish618_ov/hw64_u /dev/elish618_ov/hw64_w /dev/elish618_ov/hw32_u /dev/elish618_ov/hw32_w
chmod 0755 /dev/elish618_ov /dev/elish618_ov/hw64_u /dev/elish618_ov/hw64_w /dev/elish618_ov/hw32_u /dev/elish618_ov/hw32_w

# 原厂 charger 直接打开 panel0-backlight/brightness。充电模式结束后撤销别名。
charger_class_alias() {
  class_dir=/sys/class/$1
  alias_dir=/dev/elish618_ov/charger-$1
  [ ! -e "$class_dir/$3" ] || return 0
  [ -e "$class_dir/$2/$4" ] || return 1
  mkdir -p "$alias_dir" || return 1
  for item in "$class_dir"/*; do
    real=$(readlink -f "$item") || return 1
    case "$real" in /sys/devices/*) ;; *) return 1 ;; esac
    ln -s "$real" "$alias_dir/${item##*/}" || return 1
  done
  ln -s "$2" "$alias_dir/$3" || return 1
  mount -o bind "$alias_dir" "$class_dir" || return 1
}

if [ "$boot_mode" = charger ]; then
  # 本机从 s2idle 返回会丢失外设状态。由 charger 自己熄灭背光，按电源键再显示电量。
  /debug_ramdisk/resetprop ro.charger.enable_suspend 0
  /debug_ramdisk/resetprop ro.charger_mode_autoboot 0
  # 冷启动时背光可能晚于 early-init 注册。
  attempts=0
  while [ "$attempts" -lt 20 ]; do
    if [ -e /sys/class/backlight/ktz8866-backlight/brightness ]; then
      break
    fi
    sleep 0.1
    attempts=$((attempts + 1))
  done
  chown system:system /sys/class/backlight/ktz8866-backlight/brightness 2>/dev/null || true
  charger_class_alias backlight ktz8866-backlight panel0-backlight brightness || logk "charger backlight alias unavailable"
fi

# Health 和离线 charger 在首次扫描时确定电池路径。两颗电量计就绪后
# 注册原厂 battery 节点，保留 power_supply 的动态枚举和 USB 事件。
insmod /debug_ramdisk/elish_dual_fg.ko 2>/dev/kmsg || logk "dual fuel gauge registration failed"

# 在 audioserver 读取策略前，将 A2DP PCM 路由到 vendor 自带的 audio.bluetooth.default.so。
bt_policy=/vendor/etc/audio/audio_policy_configuration.xml
bt_policy_override=/dev/elish618_ov/audio_policy_configuration.xml
if [ -f "$bt_policy" ] && [ -f /vendor/lib64/hw/audio.bluetooth.default.so ]; then
  if /system/bin/sh /debug_ramdisk/elish618_bt_audio.sh "$bt_policy" "$bt_policy_override" &&
     chmod 0644 "$bt_policy_override" &&
     chcon u:object_r:vendor_configs_file:s0 "$bt_policy_override" &&
     mount -o bind "$bt_policy_override" "$bt_policy" 2>/dev/kmsg; then
    logk "routed Bluetooth A2DP to the software audio HAL"
  else
    logk "failed to install Bluetooth A2DP software audio policy"
  fi
fi

# 只允许电脑端显式清空安装初始化 userdata 和 metadata，避免第二阶段自动格式化。
# 同一份临时 fstab 也要保留主线 USB 磁盘路径，不改写 vendor 分区。
usb_fstab=/vendor/etc/fstab.qcom
usb_fstab_override=/dev/elish618_ov/fstab.qcom
if [ -f "$usb_fstab" ]; then
  if sed -E -e '/^\/dev\/[^[:space:]]+[[:space:]]+\/(data|metadata)[[:space:]]/s/,formattable(,|$)/\1/' \
      -e '/^\/devices\/platform\/soc\/.*[[:space:]]\/storage\/usbotg[[:space:]]/s|^[^[:space:]]+|/devices/platform/soc/a6f8800.usb/a600000.dwc3/xhci-hcd.*.auto*|' \
      "$usb_fstab" > "$usb_fstab_override" && chmod 0644 "$usb_fstab_override" &&
      chcon u:object_r:vendor_configs_file:s0 "$usb_fstab_override" &&
      mount -o bind "$usb_fstab_override" "$usb_fstab" 2>/dev/kmsg; then
    logk "registered non-formatting userdata, metadata and mainline OTG fstab"
  else
    logk "failed to install userdata and OTG fstab override"
  fi
fi

# 屏蔽已停用 4.19 专有 HAL 的独立 VINTF 片段，防止 SystemServer / hwservicemanager 阻塞等待
echo '<manifest version="1.0" type="device"/>' > /dev/elish618_ov/empty_vintf.xml
chmod 0644 /dev/elish618_ov/empty_vintf.xml
echo '<permissions/>' > /dev/elish618_ov/empty_perms.xml
chmod 0644 /dev/elish618_ov/empty_perms.xml

# 只有包含 FPC / Goodix 共用平台模块的镜像才声明指纹功能。
if [ ! -f /debug_ramdisk/elish_fpc.ko ]; then
  for pf in \
    /vendor/etc/permissions/android.hardware.fingerprint.xml \
    /vendor/etc/permissions/com.fingerprints.extension.xml \
    /vendor/etc/permissions/qti_fingerprint_interface.xml; do
    [ -f "$pf" ] && mount -o bind /dev/elish618_ov/empty_perms.xml "$pf" 2>/dev/kmsg || true
  done
fi

# 提供独立退出码 0 的空脚本（避免绑定 toybox 符号链接 /system/bin/true 时因 argv[0]=flags_health_check 退出 127）
printf '#!/system/bin/sh\nexit 0\n' > /dev/elish618_ov/noop.sh
chmod 0755 /dev/elish618_ov/noop.sh
if [ -f /system/bin/flags_health_check ]; then
  mount -o bind /dev/elish618_ov/noop.sh /system/bin/flags_health_check 2>/dev/kmsg && \
    logk "bind-mounted noop.sh onto /system/bin/flags_health_check"
fi

for vf in \
  /vendor/etc/vintf/manifest/*fingerprint*.xml \
  /vendor/etc/vintf/manifest/*fpc*.xml \
  /vendor/etc/vintf/manifest/*neuralnetworks*.xml \
  /vendor/etc/vintf/manifest/*gnss*.xml \
  /vendor/etc/vintf/manifest/*c2*.xml \
  /vendor/etc/vintf/manifest/*dolby*.xml \
  /vendor/etc/vintf/manifest/android.hardware.wifi@1.0-service.xml \
  /vendor/etc/vintf/manifest/*cit*.xml \
  /vendor/etc/vintf/manifest/*mfidoca*.xml \
  /vendor/etc/vintf/manifest/*midevauth*.xml \
  /vendor/etc/vintf/manifest/*mlipay*.xml \
  /vendor/etc/vintf/manifest/*mtdservice*.xml \
  /vendor/etc/vintf/manifest/*otrpagent*.xml \
  /vendor/etc/vintf/manifest/*tidaservice*.xml \
  /vendor/etc/vintf/manifest/*eid*.xml \
  /vendor/etc/vintf/manifest/*antdtx*.xml \
  /vendor/etc/vintf/manifest/*vsimapp*.xml \
  /vendor/etc/vintf/manifest/*sensor.communicate*.xml \
  /vendor/etc/vintf/manifest/*tetheroffload*.xml; do
  # 与上面的 Android feature 同步保留原厂 HAL 声明。
  case "$vf" in
    *fingerprint*.xml|*fpc*.xml|*mtdservice*.xml) [ ! -f /debug_ramdisk/elish_fpc.ko ] || continue ;;
  esac
  [ -f "$vf" ] && mount -o bind /dev/elish618_ov/empty_vintf.xml "$vf" 2>/dev/kmsg || true
done

if [ -f /debug_ramdisk/vulkan.adreno.so ]; then
  cp /debug_ramdisk/vulkan.adreno.so /dev/elish618_ov/hw64_u/vulkan.adreno.so
  chmod 0644 /dev/elish618_ov/hw64_u/vulkan.adreno.so
fi
if [ -f /debug_ramdisk/mapper64.elish618.so ]; then
  cp /debug_ramdisk/mapper64.elish618.so /dev/elish618_ov/hw64_u/mapper.elish618.so
  chmod 0644 /dev/elish618_ov/hw64_u/mapper.elish618.so
fi
if [ -f /debug_ramdisk/mapper32.elish618.so ]; then
  cp /debug_ramdisk/mapper32.elish618.so /dev/elish618_ov/hw32_u/mapper.elish618.so
  chmod 0644 /dev/elish618_ov/hw32_u/mapper.elish618.so
fi
if [ -f /debug_ramdisk/elish618_facesvc.jar ]; then
  # 模型和本地库来自本轮启动镜像，不从用户可写的目录加载。
  face_dir=/dev/elish618_ov/face
  mkdir -p "$face_dir"
  for file in elish618_facesvc.jar libopencv_java4.so libc++_shared.so yunet.onnx sface.onnx; do
    cp "/debug_ramdisk/$file" "$face_dir/$file"
    chmod 0644 "$face_dir/$file"
  done
  chcon -R u:object_r:system_file:s0 "$face_dir"
fi
if [ -f /debug_ramdisk/elish618_touch_settings.jar ]; then
  cp /debug_ramdisk/elish618_touch_settings.jar /dev/elish618_ov/elish618_touch_settings.jar
  chmod 0644 /dev/elish618_ov/elish618_touch_settings.jar
  chcon u:object_r:system_file:s0 /dev/elish618_ov/elish618_touch_settings.jar 2>/dev/null || true
fi
if [ -f /debug_ramdisk/camera.qcom.so ]; then
  cp /debug_ramdisk/camera.qcom.so /dev/elish618_ov/hw64_u/camera.qcom.so
  chmod 0644 /dev/elish618_ov/hw64_u/camera.qcom.so
  chcon u:object_r:vendor_file:s0 /dev/elish618_ov/hw64_u/camera.qcom.so 2>/dev/null || true
fi

# 部署主线 QDSP6 + 8x CS35L41 + VA-Macro DMIC 的 32/64 位 ALSA Audio Primary HAL (audio.primary.kona.so)
if [ -f /debug_ramdisk/audio32.primary.kona.so ]; then
  cp /debug_ramdisk/audio32.primary.kona.so /dev/elish618_ov/hw32_u/audio.primary.kona.so
  chmod 0644 /dev/elish618_ov/hw32_u/audio.primary.kona.so
  chcon u:object_r:vendor_file:s0 /dev/elish618_ov/hw32_u/audio.primary.kona.so 2>/dev/null || true
elif [ -f /vendor/lib/hw/audio.primary.default.so ]; then
  cp /vendor/lib/hw/audio.primary.default.so /dev/elish618_ov/hw32_u/audio.primary.kona.so
  chmod 0644 /dev/elish618_ov/hw32_u/audio.primary.kona.so
fi
if [ -f /debug_ramdisk/audio64.primary.kona.so ]; then
  cp /debug_ramdisk/audio64.primary.kona.so /dev/elish618_ov/hw64_u/audio.primary.kona.so
  chmod 0644 /dev/elish618_ov/hw64_u/audio.primary.kona.so
  chcon u:object_r:vendor_file:s0 /dev/elish618_ov/hw64_u/audio.primary.kona.so 2>/dev/null || true
elif [ -f /vendor/lib64/hw/audio.primary.default.so ]; then
  cp /vendor/lib64/hw/audio.primary.default.so /dev/elish618_ov/hw64_u/audio.primary.kona.so
  chmod 0644 /dev/elish618_ov/hw64_u/audio.primary.kona.so
fi

if mount -t overlay overlay -o lowerdir=/vendor/lib64/hw,upperdir=/dev/elish618_ov/hw64_u,workdir=/dev/elish618_ov/hw64_w /vendor/lib64/hw 2>/dev/kmsg; then
  chmod 0755 /vendor/lib64/hw
  logk "overlayfs mounted /vendor/lib64/hw (Turnip + mapper.elish618.so, mode 0755)"
else
  logk "overlayfs /vendor/lib64/hw failed, falling back to bind-mount"
  [ -f /debug_ramdisk/vulkan.adreno.so ] && mount -o bind /debug_ramdisk/vulkan.adreno.so /vendor/lib64/hw/vulkan.adreno.so 2>/dev/kmsg
fi

if mount -t overlay overlay -o lowerdir=/vendor/lib/hw,upperdir=/dev/elish618_ov/hw32_u,workdir=/dev/elish618_ov/hw32_w /vendor/lib/hw 2>/dev/kmsg; then
  chmod 0755 /vendor/lib/hw
  logk "overlayfs mounted /vendor/lib/hw (32-bit mapper.elish618.so, mode 0755)"
fi

# 在 zygote64 启动前挂载 GLESv2/v3 着色器属性垫片（修正 MIUIWeather 未指定 layout(location) 的夜空 2x2 象限错位）
# 注意：/system/lib64/drm 是 Bionic default 命名空间首个允许路径，原厂 libGLESv2_orig.so 放入此处才对普通非 debuggable 应用可见
if [ -f /debug_ramdisk/libGLESv2.so ] && [ -f /debug_ramdisk/libGLESv3.so ] && [ -f /system/lib64/libGLESv2.so ]; then
  mkdir -p /dev/elish618_ov/drm64_u /dev/elish618_ov/drm64_w /dev/elish618_ov/gles64
  chmod 0755 /dev/elish618_ov/drm64_u /dev/elish618_ov/drm64_w /dev/elish618_ov/gles64
  cp /system/lib64/libGLESv2.so /dev/elish618_ov/drm64_u/libGLESv2_orig.so
  chmod 0644 /dev/elish618_ov/drm64_u/libGLESv2_orig.so
  chcon u:object_r:system_lib_file:s0 /dev/elish618_ov/drm64_u/libGLESv2_orig.so 2>/dev/null || true
  if [ -f /debug_ramdisk/libcameraopt_jni.so ] && [ -f /system_ext/lib64/libcameraopt_jni.so ]; then
    cp /system_ext/lib64/libcameraopt_jni.so /dev/elish618_ov/drm64_u/libcameraopt_jni_orig.so
    chmod 0644 /dev/elish618_ov/drm64_u/libcameraopt_jni_orig.so
    chcon u:object_r:system_lib_file:s0 /dev/elish618_ov/drm64_u/libcameraopt_jni_orig.so 2>/dev/null || true
  fi
  if mount -t overlay overlay -o lowerdir=/system/lib64/drm,upperdir=/dev/elish618_ov/drm64_u,workdir=/dev/elish618_ov/drm64_w /system/lib64/drm 2>/dev/kmsg; then
    chmod 0755 /system/lib64/drm
    cp /debug_ramdisk/libGLESv2.so /dev/elish618_ov/gles64/libGLESv2.so
    cp /debug_ramdisk/libGLESv3.so /dev/elish618_ov/gles64/libGLESv3.so
    chmod 0644 /dev/elish618_ov/gles64/libGLESv2.so /dev/elish618_ov/gles64/libGLESv3.so
    chcon u:object_r:system_lib_file:s0 /dev/elish618_ov/gles64/libGLESv2.so /dev/elish618_ov/gles64/libGLESv3.so 2>/dev/null || true
    mount -o bind /dev/elish618_ov/gles64/libGLESv2.so /system/lib64/libGLESv2.so 2>/dev/kmsg
    mount -o bind /dev/elish618_ov/gles64/libGLESv3.so /system/lib64/libGLESv3.so 2>/dev/kmsg
    if [ -f /debug_ramdisk/libcameraopt_jni.so ] && [ -f /system_ext/lib64/libcameraopt_jni.so ]; then
      cp /debug_ramdisk/libcameraopt_jni.so /dev/elish618_ov/gles64/libcameraopt_jni.so
      chmod 0644 /dev/elish618_ov/gles64/libcameraopt_jni.so
      chcon u:object_r:system_lib_file:s0 /dev/elish618_ov/gles64/libcameraopt_jni.so 2>/dev/null || true
      mount -o bind /dev/elish618_ov/gles64/libcameraopt_jni.so /system_ext/lib64/libcameraopt_jni.so 2>/dev/kmsg
    fi
    logk "mounted GLESv2/v3 attribute shim + cameraopt shim (/system/lib64/drm)"
  fi
fi

# 在 zygote64/netd 启动前修补并挂载 libhwui.so 与 liboemnetdimpl.so 内存副本（恢复毛玻璃卡片背景并永久旁路 tc_limiter 后台丢包限速）
if [ -x /debug_ramdisk/elish618_gpumem_bpf ] && [ -f /system/lib64/libhwui.so ]; then
  if /debug_ramdisk/elish618_gpumem_bpf --patch-hwui /system/lib64/libhwui.so /dev/elish618_ov/libhwui.so 2>/dev/kmsg; then
    chmod 0644 /dev/elish618_ov/libhwui.so
    chcon u:object_r:system_lib_file:s0 /dev/elish618_ov/libhwui.so 2>/dev/null || true
    mount -o bind /dev/elish618_ov/libhwui.so /system/lib64/libhwui.so 2>/dev/kmsg && \
      logk "patched and bind-mounted /system/lib64/libhwui.so (blur card fallback)"
  else
    logk "skipped libhwui.so patch (signature mismatch)"
  fi
fi
if [ -x /debug_ramdisk/elish618_gpumem_bpf ] && [ -f /system_ext/lib64/liboemnetdimpl.so ]; then
  if /debug_ramdisk/elish618_gpumem_bpf --patch-oemnetd /system_ext/lib64/liboemnetdimpl.so /dev/elish618_ov/liboemnetdimpl.so 2>/dev/kmsg; then
    chmod 0644 /dev/elish618_ov/liboemnetdimpl.so
    chcon u:object_r:system_lib_file:s0 /dev/elish618_ov/liboemnetdimpl.so 2>/dev/null || true
    mount -o bind /dev/elish618_ov/liboemnetdimpl.so /system_ext/lib64/liboemnetdimpl.so 2>/dev/kmsg && \
      logk "patched and bind-mounted /system_ext/lib64/liboemnetdimpl.so (tc_limiter permanently disabled)"
  else
    logk "skipped liboemnetdimpl.so patch (signature mismatch)"
  fi
fi

# 提前抬高 kswapd 空闲页水位（64MB 基线 + 3% 异步回收窗口），关闭 zram 多页预读并保护 1s 活跃工作集，
# 根除 49MB 三缓冲 Gralloc 分配落入同步直接回收与切换时的工作集 refault 抖动。
echo 0 > /proc/sys/vm/watermark_boost_factor 2>/dev/null || true
echo 65536 > /proc/sys/vm/min_free_kbytes 2>/dev/null || true
echo 300 > /proc/sys/vm/watermark_scale_factor 2>/dev/null || true
echo 0 > /proc/sys/vm/page-cluster 2>/dev/null || true
echo 1000 > /sys/kernel/mm/lru_gen/min_ttl_ms 2>/dev/null || true
# 正常开机时避免早期 USB 控制器自动挂起。
if [ "$boot_mode" != charger ]; then
  for udev in /sys/bus/platform/devices/*a600000*/power/control /sys/class/udc/*/device/power/control; do
    [ -f "$udev" ] && echo on > "$udev" 2>/dev/null || true
  done
fi
chmod 0666 /dev/media* /dev/video* /dev/v4l-subdev* /dev/snd/* /sys/class/leds/*/brightness /sys/class/leds/*/max_brightness 2>/dev/null || true

# 设置主线 ANGLE + Turnip Vulkan 图形属性与 CCodec 录像输入平面兼容属性
if [ -x /debug_ramdisk/resetprop ]; then
  . /debug_ramdisk/elish618_common.sh
  elish_memory_props
  logk "applied ANGLE + Turnip Vulkan 120Hz graphics properties"
fi
