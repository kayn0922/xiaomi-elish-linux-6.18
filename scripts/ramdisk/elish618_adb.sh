#!/system/bin/sh
logk() { echo "elish618_adb: $*" > /dev/kmsg 2>/dev/null; }
logk "starting post-fs firmware/touch setup on $(uname -r)"

case "$(uname -r)" in
  6.*) ;;
  *) logk "non-6.x kernel, skipping"; exit 0 ;;
esac

echo 0 > /sys/fs/selinux/enforce 2>/dev/null || setenforce 0 2>/dev/null || true

# 0. 阻断 flags_health_check 因 4.19 残余服务退出卸载非 bootstrap APEX 或触发回滚重启
if [ -f /system/bin/flags_health_check ] && [ -x /dev/elish618_ov/noop.sh ] && ! mount | grep -q " /system/bin/flags_health_check "; then
  mount -o bind /dev/elish618_ov/noop.sh /system/bin/flags_health_check 2>/dev/kmsg && \
    logk "bind-mounted noop.sh onto /system/bin/flags_health_check"
fi
chmod 0666 /dev/dma_heap/system /dev/dri/card0 /dev/dri/card1 /dev/dri/renderD128 /dev/uinput /dev/uhid 2>/dev/null || true

# 把原厂小端校准值转换为 Cirrus DSP 的大端 32 位控件。以控件读回值为准，
# 不更改 persist，不运行出厂阻抗校准，也不在启动时播放测试音。
write_speaker_cal() {
  local control="$1 DSP1 Protection cd CAL_$2" value="$3"
  tinymix -D 0 "$control" "$((value >> 24 & 255))" "$((value >> 16 & 255))" \
    "$((value >> 8 & 255))" "$((value & 255))"
  [ "$(tinymix -D 0 -v "$control" | tr -d '[:space:]')" = "$(printf '%08x' "$value")" ]
}

prepare_speakers() {
  local i=0 amp path cal ambient checksum status chip dsp suffix
  # DSP 预加载之后 ALSA 才异步注册 CAL_* 控件，按原厂顺序先预加载整组。
  for amp in TRH TLH TRL TLL BRH BLH BLL BRL; do
    tinymix -D 0 "$amp DSP1 Firmware" Protection || return 1
    tinymix -D 0 "$amp DSP1 Preload Switch" 1 || return 1
  done
  # 按原厂 speaker1..8 顺序取校准值。wm_adsp 允许缺省 bin，只有加载了
  # 该位置的保护系数才能使用原厂增益。地址顺序来自 K81A 两条 I2C 总线。
  for chip in 3-0040 3-0041 3-0043 3-0042 1-0040 1-0041 1-0043 1-0042; do
    amp=$(tr -d '\000' < "/sys/bus/i2c/drivers/cs35l41/$chip/of_node/sound-name-prefix")
    suffix=$(printf '%s' "$amp" | tr A-Z a-z)
    dsp="/sys/kernel/debug/asoc/Xiaomi-Pad-5-Pro/cs35l41.$chip/DSP1"
    [ "$(cat "$dsp/bin_file_name")" = "cirrus/cs35l41-dsp1-spk-prot-elish-$suffix.bin" ] || return 1
    [ "$(cat "$dsp/booted")" = Y ] || return 1
    i=$((i+1))
    path="/mnt/vendor/persist/audio/cs35l41_cal_spk$i"
    read -r status cal ambient checksum <<EOF
$(awk -F '[ =,]+' '{print $2, $6, $8, $10}' "$path.txt")
EOF
    [ "$status" = 1 ] && [ "$cal" -gt 0 ] && [ "$checksum" = "$((cal + status))" ] || return 1
    [ "$(od -An -tu4 "$path.bin" | tr -d '[:space:]')" = "$cal" ] || return 1
    write_speaker_cal "$amp" R "$cal" || return 1
    write_speaker_cal "$amp" AMBIENT "$ambient" || return 1
    write_speaker_cal "$amp" STATUS "$status" || return 1
    write_speaker_cal "$amp" CHECKSUM "$checksum" || return 1
  done
  setprop vendor.audio.elish.protection.ready 1
}

# 1. 构建主线 Linux 6.18 固件映射目录 (/dev/elish618_fw)
umask 022
mkdir -p /dev/elish618_fw/novatek /dev/elish618_fw/qcom/sm8250/xiaomi/elish /dev/elish618_fw/ath11k/QCA6390/hw2.0 /dev/elish618_fw/qca
echo -n "/dev/elish618_fw" > /sys/module/firmware_class/parameters/path 2>/dev/null || true

# wm_adsp 使用小写的板名和功放位置选取系数。每颗 CS35L41 只使用自己的
# 参数文件，不能把一份通用 bin 同时应用到高音、低音和左右声道。
mkdir -p /dev/elish618_fw/cirrus
ln -sf /vendor/firmware/cs35l41-dsp1-spk-prot.wmfw /dev/elish618_fw/cirrus/cs35l41-dsp1-spk-prot-elish.wmfw
for amp in TRH TLH TRL TLL BRH BLH BLL BRL; do
  suffix=$(printf '%s' "$amp" | tr A-Z a-z)
  ln -sf "/vendor/firmware/$amp-cs35l41-dsp1-spk-prot.bin" "/dev/elish618_fw/cirrus/cs35l41-dsp1-spk-prot-elish-$suffix.bin"
done

# 映射 K81A 的触控和手写笔固件，优先使用 ramdisk 中从原厂提取的两个面板版本。
if [ -f /debug_ramdisk/nt36523-csot.bin ]; then
  ln -sf /debug_ramdisk/nt36523-csot.bin /dev/elish618_fw/novatek/nt36523-csot.bin
fi
if [ -f /debug_ramdisk/nt36523-boe.bin ]; then
  ln -sf /debug_ramdisk/nt36523-boe.bin /dev/elish618_fw/novatek/nt36523-boe.bin
fi
for fwdir in /vendor/firmware /vendor/etc/firmware; do
  if [ -f "$fwdir/novatek_nt36523_k81a_fw01.bin" ] && [ ! -e /dev/elish618_fw/novatek/nt36523-csot.bin ]; then
    ln -sf "$fwdir/novatek_nt36523_k81a_fw01.bin" /dev/elish618_fw/novatek/nt36523-csot.bin
  fi
  if [ -f "$fwdir/novatek_nt36523_k81a_fw02_pen.bin" ] && [ ! -e /dev/elish618_fw/novatek/nt36523-boe.bin ]; then
    ln -sf "$fwdir/novatek_nt36523_k81a_fw02_pen.bin" /dev/elish618_fw/novatek/nt36523-boe.bin
  fi
done

# 映射高通 ADSP / CDSP / SLPI 分段固件并唤醒远程处理器（电池管理 / GLINK / 传感器）
if [ -d /vendor/firmware_mnt/image ]; then
  for dsp in adsp cdsp slpi venus; do
    if [ -f "/vendor/firmware_mnt/image/${dsp}.mdt" ]; then
      ln -sf "/vendor/firmware_mnt/image/${dsp}.mdt" "/dev/elish618_fw/qcom/sm8250/xiaomi/elish/${dsp}.mbn"
      for seg in /vendor/firmware_mnt/image/${dsp}.*; do
        [ -f "$seg" ] && ln -sf "$seg" "/dev/elish618_fw/qcom/sm8250/xiaomi/elish/$(basename "$seg")"
      done
    fi
  done
  if [ -d /vendor/firmware_mnt/image/qca6390 ]; then
    [ -f /vendor/firmware_mnt/image/qca6390/amss20.bin ] && \
      ln -sf /vendor/firmware_mnt/image/qca6390/amss20.bin /dev/elish618_fw/ath11k/QCA6390/hw2.0/amss.bin
    [ -f /vendor/firmware_mnt/image/qca6390/m3.bin ] && \
      ln -sf /vendor/firmware_mnt/image/qca6390/m3.bin /dev/elish618_fw/ath11k/QCA6390/hw2.0/m3.bin
    # elish 硬件认证型号为 M2105K81AC (代号 k81a)，必须优先使用 bd_k81a.elf 而非平板 5 标准版 bd_k81.elf
    if [ -f /vendor/firmware_mnt/image/qca6390/bd_k81a.elf ]; then
      ln -sf /vendor/firmware_mnt/image/qca6390/bd_k81a.elf /dev/elish618_fw/ath11k/QCA6390/hw2.0/board.bin
    elif [ -f /vendor/firmware_mnt/image/qca6390/bd_k81.elf ]; then
      ln -sf /vendor/firmware_mnt/image/qca6390/bd_k81.elf /dev/elish618_fw/ath11k/QCA6390/hw2.0/board.bin
    fi
    [ -f /vendor/firmware_mnt/image/qca6390/regdb.bin ] && \
      ln -sf /vendor/firmware_mnt/image/qca6390/regdb.bin /dev/elish618_fw/ath11k/QCA6390/hw2.0/regdb.bin
  fi
fi
if [ -d /vendor/bt_firmware/image ]; then
  for bf in /vendor/bt_firmware/image/*; do
    [ -f "$bf" ] && ln -sf "$bf" "/dev/elish618_fw/qca/$(basename "$bf")"
  done
fi

# 异步加载主线 Venus。按 video4linux 下的 qcom-venus-decoder / encoder 名称识别，编号由探测顺序决定。
(
  for vko in v4l2-mem2mem.ko videobuf2-dma-contig.ko venus-core.ko venus-dec.ko venus-enc.ko; do
    if [ -f "/debug_ramdisk/${vko}" ]; then
      insmod "/debug_ramdisk/${vko}" 2>/dev/kmsg && logk "loaded ${vko}" || logk "insmod ${vko} failed"
    fi
  done
  chmod 0666 /dev/video* /dev/media* /dev/v4l-subdev* 2>/dev/null || true
) &

# 关闭 QCA6390 主线 ath11k 损坏的硬件 TX 校验和卸载（避免带 SACK/Timestamp 选项的 TCP 头校验和错误导致下载跌至数十 KB/s），关闭省电并开启多核 RPS 分流
# 注意：/system/bin/iw 与 /system/bin/ethtool 均依赖 /apex/com.android.runtime，必须通过 nsenter -t 1 -m 进入运行时命名空间执行
run_iw() {
  /system/bin/nsenter -t 1 -m -- /system/bin/iw "$@" 2>/dev/null || /system/bin/iw "$@" 2>/dev/null
}

tune_wifi_netdev() {
  nd="$1"
  [ -d "/sys/class/net/$nd" ] || return 0
  if [ "$nd" = wlan0 ] && [ "$SCREEN_PERF_STATE" = idle ]; then
    run_iw dev "$nd" set power_save on || true
  else
    run_iw dev "$nd" set power_save off || true
  fi
  if /system/bin/nsenter -t 1 -m -- /system/bin/ethtool -K "$nd" tx off >/dev/null 2>&1; then
    for rq in "/sys/class/net/$nd/queues/rx-"*/rps_cpus; do
      [ -f "$rq" ] && echo fe > "$rq" 2>/dev/null || true
    done
  fi
}

# 创建并保持固定 NVRAM MAC 的 Wi-Fi Direct 专用接口 p2p0（澎湃智联/跨屏协同绑定固定接口名与对端信任 MAC）
ensure_p2p0() {
  [ -d /sys/class/net/wlan0 ] || return 0
  # 仅缓存已读取的原厂地址。persist 未就绪时仍会在下一轮重试。
  if [ -z "$nv_p2p" ]; then
    nv_p2p=$(sed -n 's/^wlan0=\([0-9A-Fa-f]\{2\}\)\([0-9A-Fa-f]\{2\}\)\([0-9A-Fa-f]\{2\}\)\([0-9A-Fa-f]\{2\}\)\([0-9A-Fa-f]\{2\}\)\([0-9A-Fa-f]\{2\}\).*/\1:\2:\3:\4:\5:\6/p' /mnt/vendor/persist/wlan/wlan_mac.bin 2>/dev/null | tr 'A-F' 'a-f' | head -n 1)
  fi
  wmac="$nv_p2p"
  [ -z "$wmac" ] && wmac=$(cat /sys/class/net/wlan0/address 2>/dev/null)
  case "$wmac" in
    00:00:00:00:00:00|"") return 0 ;;
  esac
  b0=$(( (0x${wmac%%:*} ^ 0x02) | 0x02 ))
  [ "$b0" -eq "$((0x${wmac%%:*}))" ] && b0=$(( b0 ^ 0x04 ))
  pmac=$(printf "%02x:%s" "$b0" "${wmac#*:}")
  if [ -d /sys/class/net/p2p0 ]; then
    pmac_cur=$(cat /sys/class/net/p2p0/address 2>/dev/null)
    if [ "$pmac_cur" = "$pmac" ]; then
      return 0
    fi
    run_iw dev p2p0 del || true
  fi
  phy_name=$(basename "$(readlink /sys/class/net/wlan0/phy80211 2>/dev/null)" 2>/dev/null)
  [ -z "$phy_name" ] && phy_name=phy0
  if run_iw phy "$phy_name" interface add p2p0 type managed addr "$pmac"; then
    tune_wifi_netdev p2p0
    /debug_ramdisk/resetprop wifi.direct.interface p2p0 2>/dev/null || true
    logk "p2p0 ready on $phy_name (mac=$pmac)"
  fi
}

# 地区由 Android 和自管频规的 QCA6390 处理，不在驱动重绑时覆盖国家码。
(
  echo "reno bbr cubic" > /proc/sys/net/ipv4/tcp_allowed_congestion_control 2>/dev/null || true
  echo cubic > /proc/sys/net/ipv4/tcp_congestion_control 2>/dev/null || true
  if [ ! -d /sys/class/net/wlan0 ] && [ -d /sys/bus/pci/devices/0000:01:00.0 ]; then
    [ -e /sys/bus/pci/drivers/ath11k_pci/0000:01:00.0 ] && \
      echo 0000:01:00.0 > /sys/bus/pci/drivers/ath11k_pci/unbind 2>/dev/null || true
    echo 0000:01:00.0 > /sys/bus/pci/drivers/ath11k_pci/bind 2>/dev/kmsg || true
  fi
  w=0
  while [ $w -lt 80 ] && [ ! -d /sys/class/net/wlan0 ]; do
    sleep 0.1
    w=$((w + 1))
  done
  if [ -d /sys/class/net/wlan0 ]; then
    pwait_w=0
    while [ $pwait_w -lt 40 ] && [ ! -f /mnt/vendor/persist/wlan/wlan_mac.bin ]; do
      sleep 0.1
      pwait_w=$((pwait_w + 1))
    done
    nv_mac=$(sed -n 's/^wlan0=\([0-9A-Fa-f]\{2\}\)\([0-9A-Fa-f]\{2\}\)\([0-9A-Fa-f]\{2\}\)\([0-9A-Fa-f]\{2\}\)\([0-9A-Fa-f]\{2\}\)\([0-9A-Fa-f]\{2\}\).*/\1:\2:\3:\4:\5:\6/p' /mnt/vendor/persist/wlan/wlan_mac.bin 2>/dev/null | tr 'A-F' 'a-f' | head -n 1)
    [ -z "$nv_mac" ] && nv_mac="02:00:63:90:00:01"
    cur_mac=$(cat /sys/class/net/wlan0/address 2>/dev/null)
    if [ "$cur_mac" != "$nv_mac" ]; then
      /system/bin/ip link set dev wlan0 down 2>/dev/null || true
      /system/bin/ip link set dev wlan0 address "$nv_mac" 2>/dev/null || true
    fi
    tune_wifi_netdev wlan0
    ensure_p2p0
    touch /dev/wlan 2>/dev/null || true
    chmod 0666 /dev/wlan 2>/dev/null || true
    /debug_ramdisk/resetprop wifi.interface wlan0 2>/dev/null || true
    /debug_ramdisk/resetprop wifi.direct.interface p2p0 2>/dev/null || true
    /debug_ramdisk/resetprop wlan.driver.status ok 2>/dev/null || true
    logk "wlan0 ready (mac=$(cat /sys/class/net/wlan0/address 2>/dev/null), tx=off, rps=fe, cc=cubic)"
  fi
) &

# 挂载 SLPI HexagonFS 内存目录并拉起 elish618_hexagonrpcd，唤醒 SLPI 传感器协处理器 (LSM6DSO 加速度计/陀螺仪 + TCS3701 光感)
(
  setprop ctl.stop vendor.sensors-hal-1-0 2>/dev/null || true
  pwait=0
  while [ $pwait -lt 60 ] && [ ! -d /mnt/vendor/persist/sensors/registry ]; do
    sleep 0.1
    pwait=$((pwait + 1))
  done
  rm -rf /dev/elish618_hfs
  mkdir -p /dev/elish618_hfs
  mount -t tmpfs -o mode=0755 tmpfs /dev/elish618_hfs 2>/dev/null || true
  mkdir -p /dev/elish618_hfs/sensors/registry /dev/elish618_hfs/socinfo
  ln -sf /vendor/etc/acdbdata /dev/elish618_hfs/acdb
  ln -sf /vendor/dsp /dev/elish618_hfs/dsp
  ln -sf /vendor/etc/sensors/config /dev/elish618_hfs/sensors/config
  ln -sf /vendor/etc/sensors/sns_reg_config /dev/elish618_hfs/sensors/sns_reg.conf
  cp -r /mnt/vendor/persist/sensors/* /dev/elish618_hfs/sensors/registry/ 2>/dev/null || true
  chmod -R 0777 /dev/elish618_hfs/sensors/registry 2>/dev/null || true

  echo "ELISH" > /dev/elish618_hfs/socinfo/hw_platform
  echo "0" > /dev/elish618_hfs/socinfo/platform_subtype
  echo "0" > /dev/elish618_hfs/socinfo/platform_subtype_id
  echo "131072" > /dev/elish618_hfs/socinfo/platform_version
  cat /sys/devices/soc0/soc_id > /dev/elish618_hfs/socinfo/soc_id 2>/dev/null || echo "356" > /dev/elish618_hfs/socinfo/soc_id
  cat /sys/devices/soc0/revision > /dev/elish618_hfs/socinfo/revision 2>/dev/null || echo "2.1" > /dev/elish618_hfs/socinfo/revision

  # SSC 只对启动清单里的类型计数，运行时追加的类型会让本次枚举多等 8 秒。
  # 预填 elish 连续 9 次开机都上报的类型。追加写入仅落到 tmpfs，保留原厂校准目录。
  sensor_list=/mnt/vendor/persist/sensors/sensors_list.txt
  sensor_cache=/dev/elish618_ov/sensors_list.txt
  if [ -f "$sensor_list" ] && ! grep -qF " $sensor_list " /proc/self/mounts; then
    if printf '%s\n' accel gyro 3d_signature NonUi ambient_light ambient_light_back \
        ambient_light_cal_strm ambient_light_cal_strm_back cct_front cct_front_strm \
        device_orient game_rv geomag_rv gravity gyro_cal knuckle mag mag_cal oem13 \
        oem_step_detector ori pedometer pickup psmd resampler rotv screen_down \
        sensor_temperature sig_motion tilt > "$sensor_cache" &&
       chown system:system "$sensor_cache" && chmod 0644 "$sensor_cache" &&
       chcon u:object_r:vendor_persist_sensors_file:s0 "$sensor_cache" &&
       mount -o bind "$sensor_cache" "$sensor_list" 2>/dev/kmsg; then
      logk "prepared SSC sensor list in memory"
    else
      logk "SSC sensor list overlay unavailable, using vendor discovery"
    fi
  fi

  # 先停旧的 SLPI 实例，再让监听进程打开新一代 FastRPC 节点。
  # 两个 SDSP 域共用同一个设备。先建立根域监听，再启动传感器域。
  slpi_state=
  for rp in /sys/class/remoteproc/remoteproc*; do
    [ "$(cat "$rp/name" 2>/dev/null)" = slpi ] || continue
    slpi_state=$rp/state
    if [ "$(cat "$slpi_state")" = running ]; then
      echo stop > "$slpi_state" || logk "could not stop previous SLPI instance"
    fi
    break
  done
  registry=/dev/elish618_hfs/sensors/registry/registry/registry
  registry_start=/dev/elish618_hfs/registry_start
  touch "$registry_start"
  root_ready=/dev/elish618_hfs/sdsp_root_ready
  (
    while true; do
      if [ -e /dev/fastrpc-sdsp ]; then
        ELISH_SDSP_ROOT=1 /debug_ramdisk/elish618_hexagonrpcd -f /dev/fastrpc-sdsp -d sdsp -R /dev/elish618_hfs >/dev/null 2>&1
        rm -f "$root_ready"
      fi
      sleep 0.05
    done
  ) &
  (
    while true; do
      if [ -e /dev/fastrpc-sdsp ]; then
        chmod 0666 /dev/fastrpc-* 2>/dev/null || true
        # 等待 init2 确认，旧版固件不响应时仍保留独立启动传感器域的能力。
        sw=0
        while [ ! -e "$root_ready" ] && [ "$sw" -lt 25 ]; do
          sleep 0.02
          sw=$((sw + 1))
        done
        /debug_ramdisk/elish618_hexagonrpcd -f /dev/fastrpc-sdsp -d sdsp -s -R /dev/elish618_hfs >/dev/null 2>&1
      fi
      sleep 0.05
    done
  ) &
  (
    while true; do
      if [ -e /dev/fastrpc-adsp ]; then
        chmod 0666 /dev/fastrpc-* 2>/dev/null || true
        /debug_ramdisk/elish618_hexagonrpcd -f /dev/fastrpc-adsp -d adsp -R /dev/elish618_hfs >/dev/null 2>&1
      fi
      sleep 0.2
    done
  ) &
  for rp in /sys/class/remoteproc/remoteproc*; do
    rp_name=$(cat "$rp/name" 2>/dev/null)
    rp_state=$(cat "$rp/state" 2>/dev/null)
    if [ "$rp_state" = "offline" ]; then
      echo start > "$rp/state" 2>/dev/null && logk "started $(basename "$rp") ($rp_name)" || true
    fi
  done

  # 只看进程和 remoteproc 的 running 会漏掉只读了 hw_platform 就停住的故障。
  # 复制的旧配置不计入进度。检查本次启动在 tmpfs 生成的光感与惯性传感器配置。
  registry_loaded() {
    [ "$registry/lsm6dso_0" -nt "$registry_start" ] &&
      [ "$registry/tcs3701" -nt "$registry_start" ]
  }
  wait_registry() {
    remaining=40
    while [ "$remaining" -gt 0 ]; do
      registry_loaded && return 0
      sleep 0.05
      remaining=$((remaining - 1))
    done
    registry_loaded
  }
  # 仅在开机初始化阶段、HAL 尚未开始枚举时允许一次恢复。配置已开始写入时
  # 不打断正在加载的 SLPI，避免对正常但较慢的冷启动重复复位。
  if ! wait_registry && [ -n "$slpi_state" ] && [ -f "$registry_start" ] &&
     [ "$(getprop init.svc.vendor.sensors-hal-1-0)" = stopped ] &&
     [ "$(cat "$slpi_state")" = running ] &&
     recent=$(find "$registry" -type f -newer "$registry_start" -print -quit 2>/dev/null) &&
     [ -z "$recent" ]; then
    logk "no SLPI registry writes, retrying sensor initialization once"
    if echo stop > "$slpi_state"; then
      rm -f "$root_ready"
      echo start > "$slpi_state" && wait_registry || logk "SLPI retry did not complete"
    fi
  fi
  if registry_loaded; then
    logk "SLPI refreshed motion and light sensor registry"
  else
    logk "SLPI registry incomplete, allowing vendor discovery"
  fi
  chmod 0666 /dev/fastrpc-* /dev/snd/* /sys/class/leds/*/brightness /sys/class/leds/*/max_brightness 2>/dev/null || true
  # class_start 可能已经启动 HAL，直接 start 可避免打断枚举并再等一次重启节流。
  setprop ctl.start vendor.sensors-hal-1-0 2>/dev/null || logk "sensor HAL start request failed"
  # ADSP 刚启动时，Q6AFE 的首次时钟申请偶尔超时，内核不会自动重试 -ETIMEDOUT。
  # va_macro 禁用了驱动目录的 bind，使用平台总线重新匹配，绝不解绑工作中的声卡。
  swait=0
  while [ $swait -lt 60 ] && [ ! -e /dev/snd/controlC0 ]; do
    for audio_id in 33c0000.pinctrl 3370000.codec; do
      audio_dev=/sys/bus/platform/devices/$audio_id
      [ ! -L "$audio_dev/driver" ] || continue
      [ "$(cat "$audio_dev/waiting_for_supplier" 2>/dev/null)" = "0" ] || continue
      echo "$audio_id" 2>/dev/null > /sys/bus/platform/drivers_probe || continue
      # drivers_probe 写入成功也可能只是延迟探测，需核实实际绑定关系。
      [ ! -L "$audio_dev/driver" ] || logk "audio reprobe bound $audio_id"
    done
    sleep 0.2
    swait=$((swait + 1))
  done
  [ -e /dev/snd/controlC0 ] || logk "WCD938x sound card unavailable after audio reprobe"
  # 只有完整线刷包的板级树提供每颗功放的系数选择信息。独立于传感器启动。
  if [ -e /sys/bus/i2c/drivers/cs35l41/3-0040/of_node/cirrus,subsystem-id ]; then
    (prepare_speakers && logk "CS35L41 protection calibrated on all eight amps" ||
      logk "CS35L41 calibration incomplete") &
  fi
  chmod 0666 /dev/snd/* /sys/class/leds/*/brightness /sys/class/leds/*/max_brightness 2>/dev/null || true
  setprop ctl.start micharge-hal-1-0 2>/dev/null || true
) &

# 优化主线 Adreno 650 GPU、UFS 与 Kryo 585 CPU schedutil 响应（亮屏保底消除侧滑返回延迟，息屏自动放宽省电）
apply_perf_floors() {
  if [ "$1" = "idle" ]; then
    echo 300000 > /sys/devices/system/cpu/cpufreq/policy0/scaling_min_freq 2>/dev/null || true
    echo 710400 > /sys/devices/system/cpu/cpufreq/policy4/scaling_min_freq 2>/dev/null || true
    echo 844800 > /sys/devices/system/cpu/cpufreq/policy7/scaling_min_freq 2>/dev/null || true
    for gdf in /sys/class/devfreq/*gpu*; do
      [ -d "$gdf" ] && echo 305000000 > "$gdf/min_freq" 2>/dev/null || true
    done
    for udf in /sys/class/devfreq/*ufshc*; do
      [ -d "$udf" ] && echo 37500000 > "$udf/min_freq" 2>/dev/null || true
    done
  else
    echo 1248000 > /sys/devices/system/cpu/cpufreq/policy0/scaling_min_freq 2>/dev/null || true
    echo 1958400 > /sys/devices/system/cpu/cpufreq/policy4/scaling_min_freq 2>/dev/null || true
    echo 2265600 > /sys/devices/system/cpu/cpufreq/policy7/scaling_min_freq 2>/dev/null || true
    for sg in /sys/devices/system/cpu/cpufreq/policy*/schedutil; do
      if [ -d "$sg" ]; then
        echo 0 > "$sg/rate_limit_us" 2>/dev/null || echo 0 > "$sg/up_rate_limit_us" 2>/dev/null || true
      fi
    done
    for gdf in /sys/class/devfreq/*gpu*; do
      if [ -d "$gdf" ]; then
        echo 10 > "$gdf/polling_interval" 2>/dev/null || true
        echo 670000000 > "$gdf/min_freq" 2>/dev/null || echo 587000000 > "$gdf/min_freq" 2>/dev/null || true
      fi
    done
    for udf in /sys/class/devfreq/*ufshc*; do
      [ -d "$udf" ] && echo 300000000 > "$udf/min_freq" 2>/dev/null || true
    done
  fi
}
apply_perf_floors active

# 加载 NT36523 SPI 电容触控模块（严格等待 elish618_composer3 完成 1->0->1 双通道 DSI 复位亮屏后再加载，防止冲掉 TDDI SRAM 固件）
if [ -f /debug_ramdisk/nt36523_ts.ko ]; then
  dwait=0
  while [ $dwait -lt 50 ] && [ ! -f /dev/elish618_drm_ready ]; do
    sleep 0.1
    dwait=$((dwait + 1))
  done
  sleep 0.3
  insmod /debug_ramdisk/nt36523_ts.ko 2>/dev/kmsg && logk "loaded nt36523_ts.ko touchscreen module" || logk "insmod nt36523_ts.ko failed"
fi

# 原生 adbd 随 APEX 启动。此脚本只负责系统服务调优，不改写 USB 开关。
. /debug_ramdisk/elish618_adb_guardian.sh
