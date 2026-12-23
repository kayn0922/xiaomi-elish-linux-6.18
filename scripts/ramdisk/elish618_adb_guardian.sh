#!/system/bin/sh
# 保留显示、供电和无线联网任务，不再启动或重启第二个 ADB 进程。
SF_LOCKED=0
BOOT_TUNED=0
WLAN_WAS_UP=0
WIFI_PS_TICK=0
WIFI_IDLE_DROPS=
WIFI_SCAN_DROPS=
WIFI_SCAN_RETRY=0
WIFI_SCAN_SUSPENDS=
WIFI_SCAN_AFTER=0
WIFI_SCAN_WINDOW_END=0
WIFI_RESCAN_TICK=0
WIFI_PNO_PAUSED=0
WIFI_IDLE_SUPPLICANT=
WIFI_WAIT_SECONDS=4
SCREEN_PERF_STATE="active"

# 这里的 QCA6390 只支持 WoW 网络检测，ath11k 没有 sched_scan_start。
# 仅在息屏时避开失败闹钟；未来驱动若提供 PNO，则沿用框架策略。
pause_unavailable_pno() {
  [ "$(cat /sys/class/net/wlan0/device/vendor 2>/dev/null)" = 0x17cb ] || return 1
  [ "$(cat /sys/class/net/wlan0/device/device 2>/dev/null)" = 0x1101 ] || return 1
  [ "$(getprop ro.product.device)" = elish ] || return 1
  /system/bin/nsenter -t 1 -m -- /system/bin/dumpsys wifi 2>/dev/null |
    awk '/^SupportedFeatures: / { known = 1; pno = /WIFI_FEATURE_PNO/ }
         /^mPnoScanEnabledByFramework: true$/ { enabled = 1 }
         END { exit !(known && !pno && enabled) }' || return 1
  /system/bin/nsenter -t 1 -m -- /system/bin/cmd wifi set-pno-scan disabled >/dev/null 2>&1 || return 1
  WIFI_PNO_PAUSED=1
}

request_wifi_scan() {
  # WifiSettingsStore 的 2 是飞行模式下手动开启，3 则是被飞行模式关闭。
  case "$(/system/bin/nsenter -t 1 -m -- /system/bin/cmd settings get global wifi_on 2>/dev/null)" in
    1|2) ;;
    *) return 0 ;;
  esac
  # 只请求普通扫描，不指定网络，保留系统自动加入和认证策略。
  /system/bin/nsenter -t 1 -m -- /system/bin/cmd wifi start-scan >/dev/null 2>&1 || logk "Wi-Fi scan request failed"
}

# 息屏后降低常驻轮询频率，亮屏的性能切换由 Composer3 同步完成。
while true; do
  if [ "$SCREEN_PERF_STATE" = idle ]; then
    if ! supplicant=$(/debug_ramdisk/elish618_wait_wifi "$WIFI_IDLE_SUPPLICANT" "$WIFI_WAIT_SECONDS"); then
      sleep "$WIFI_WAIT_SECONDS"
      supplicant=$(getprop init.svc_debug_pid.wpa_supplicant)
    fi
    WIFI_WAIT_SECONDS=4
  else
    sleep 1
  fi
  if [ "$SF_LOCKED" -eq 0 ] && [ "$(getprop init.svc.surfaceflinger 2>/dev/null)" = "running" ]; then
    /system/bin/service call SurfaceFlinger 1035 i32 0 >/dev/null 2>&1 && SF_LOCKED=1 || true
    sf_pid=$(pidof surfaceflinger 2>/dev/null)
    if [ -n "$sf_pid" ]; then
      echo "$sf_pid" > /dev/cpuset/display-performance/cgroup.procs 2>/dev/null || true
      echo "$sf_pid" > /dev/cpuctl/display/cgroup.procs 2>/dev/null || true
    fi
  fi
  if [ "$BOOT_TUNED" -eq 0 ] && [ "$(getprop sys.boot_completed 2>/dev/null)" = "1" ]; then
    BOOT_TUNED=1
    /system/bin/nsenter -t 1 -m -- /system/bin/service call SurfaceFlinger 1035 i32 0 >/dev/null 2>&1 || true
    /system/bin/nsenter -t 1 -m -- /system/bin/cmd settings put system peak_refresh_rate 120.0 2>/dev/null || true
    /system/bin/nsenter -t 1 -m -- /system/bin/cmd settings put system min_refresh_rate 120.0 2>/dev/null || true
    /system/bin/nsenter -t 1 -m -- /system/bin/cmd settings put system user_refresh_rate 120 2>/dev/null || true
    /system/bin/nsenter -t 1 -m -- /system/bin/cmd settings put system speed_mode 1 2>/dev/null || true
    /system/bin/nsenter -t 1 -m -- /system/bin/cmd device_config put surface_flinger_native_boot toolkit_set_frame_rate_read_only false 2>/dev/null || true
    /system/bin/nsenter -t 1 -m -- /system/bin/cmd settings put system accelerometer_rotation 1 2>/dev/null || true
    # 保数据升级和临时启动沿用机主的锁屏延时，不接管应用私有文件。
    /system/bin/nsenter -t 1 -m -- /system/bin/cmd settings put system deviceLevelList "v:1,c:3,g:3" 2>/dev/null || true
    # 仅在首次配置时写入默认动画、模糊和亮度设置。
    if [ ! -f /data/system/.elish618_anim_init_v7 ]; then
      /system/bin/nsenter -t 1 -m -- /system/bin/cmd settings put system miui_home_animation_rate 1 2>/dev/null || true
      /system/bin/nsenter -t 1 -m -- /system/bin/cmd settings put system background_blur_enable 1 2>/dev/null || true
      /system/bin/nsenter -t 1 -m -- /system/bin/cmd settings put secure background_blur_enable 1 2>/dev/null || true
      /system/bin/nsenter -t 1 -m -- /system/bin/cmd settings put secure material_style 1 2>/dev/null || true
      /system/bin/nsenter -t 1 -m -- /system/bin/cmd settings put global enable_back_animation 1 2>/dev/null || true
      /system/bin/nsenter -t 1 -m -- /system/bin/cmd settings put global window_animation_scale 1.0 2>/dev/null || true
      /system/bin/nsenter -t 1 -m -- /system/bin/cmd settings put global transition_animation_scale 1.0 2>/dev/null || true
      /system/bin/nsenter -t 1 -m -- /system/bin/cmd settings put global animator_duration_scale 1.0 2>/dev/null || true
      /system/bin/nsenter -t 1 -m -- /system/bin/cmd settings put system screen_brightness_mode 0 2>/dev/null || true
      /system/bin/nsenter -t 1 -m -- /system/bin/cmd settings put system screen_brightness 128 2>/dev/null || true
      /system/bin/nsenter -t 1 -m -- /system/bin/cmd display set-brightness 0.5 2>/dev/null || true
      touch /data/system/.elish618_anim_init_v7 2>/dev/null || true
    fi
    # 覆盖原厂 init.rc on property:sys.boot_completed=1 写回的 watermark_scale_factor=1 与低频保底
    echo 0 > /proc/sys/vm/watermark_boost_factor 2>/dev/null || true
    echo 65536 > /proc/sys/vm/min_free_kbytes 2>/dev/null || true
    echo 300 > /proc/sys/vm/watermark_scale_factor 2>/dev/null || true
    echo 0 > /proc/sys/vm/page-cluster 2>/dev/null || true
    echo 1000 > /sys/kernel/mm/lru_gen/min_ttl_ms 2>/dev/null || true
    apply_perf_floors active
    SCREEN_PERF_STATE="active"
    chmod 0666 /dev/media* /dev/video* /dev/v4l-subdev* /dev/snd/* /sys/class/leds/*/brightness /sys/class/leds/*/max_brightness 2>/dev/null || true
    (
      sleep 5
      echo 0 > /proc/sys/vm/watermark_boost_factor 2>/dev/null || true
      echo 65536 > /proc/sys/vm/min_free_kbytes 2>/dev/null || true
      echo 300 > /proc/sys/vm/watermark_scale_factor 2>/dev/null || true
      echo 0 > /proc/sys/vm/page-cluster 2>/dev/null || true
      echo 1000 > /sys/kernel/mm/lru_gen/min_ttl_ms 2>/dev/null || true
      if [ "$(cat /sys/class/backlight/ktz8866-backlight/bl_power 2>/dev/null)" = 0 ]; then
        apply_perf_floors active
      fi
      chmod 0666 /dev/media* /dev/video* /dev/v4l-subdev* /dev/snd/* /sys/class/leds/*/brightness /sys/class/leds/*/max_brightness 2>/dev/null || true
    ) &
    if [ ! -f /data/system/.elish618_stayon_clean_v1 ]; then
      /system/bin/nsenter -t 1 -m -- /system/bin/cmd settings put global stay_on_while_plugged_in 0 2>/dev/null || true
      /system/bin/nsenter -t 1 -m -- /system/bin/cmd settings put secure screensaver_enabled 0 2>/dev/null || true
      /system/bin/nsenter -t 1 -m -- /system/bin/cmd settings put secure doze_always_on 0 2>/dev/null || true
      touch /data/system/.elish618_stayon_clean_v1 2>/dev/null || true
    elif [ "$(/system/bin/nsenter -t 1 -m -- /system/bin/cmd settings get global stay_on_while_plugged_in 2>/dev/null)" = "15" ]; then
      /system/bin/nsenter -t 1 -m -- /system/bin/cmd settings put global stay_on_while_plugged_in 0 2>/dev/null || true
    fi
    if [ ! -f /data/system/.elish618_pkg_disabled_v1 ]; then
      /system/bin/nsenter -t 1 -m -- /system/bin/pm disable-user --user 0 com.goodix.gftest >/dev/null 2>&1 || true
      /system/bin/nsenter -t 1 -m -- /system/bin/pm disable-user --user 0 com.xiaomi.aicr >/dev/null 2>&1 || true
      touch /data/system/.elish618_pkg_disabled_v1 2>/dev/null || true
    fi
    /system/bin/nsenter -t 1 -m -- /system/bin/cmd settings put global wifi_power_save 0 2>/dev/null || true
    # 关闭澎湃云控网络优先级/后台流量丢包限速开关与已连接状态跨信道定位扫频（保留 ble_scan_always_enabled=1 供澎湃妙享发现）
    /system/bin/nsenter -t 1 -m -- /system/bin/cmd settings put global cloud_network_priority_enabled off 2>/dev/null || true
    /system/bin/nsenter -t 1 -m -- /system/bin/cmd settings put global cloud_mtk_wifi_traffic_priority_mode off 2>/dev/null || true
    /system/bin/nsenter -t 1 -m -- /system/bin/cmd settings put global wifi_scan_always_enabled 0 2>/dev/null || true
    /system/bin/nsenter -t 1 -m -- /system/bin/cmd settings put global ble_scan_always_enabled 1 2>/dev/null || true
    echo on > /sys/bus/pci/devices/0000:00:00.0/power/control 2>/dev/null || true
    echo on > /sys/bus/pci/devices/0000:01:00.0/power/control 2>/dev/null || true
    for aspm_f in /sys/bus/pci/devices/0000:01:00.0/link/*aspm*; do
      [ -f "$aspm_f" ] && echo 0 > "$aspm_f" 2>/dev/null || true
    done
    echo "reno bbr cubic" > /proc/sys/net/ipv4/tcp_allowed_congestion_control 2>/dev/null || true
    echo cubic > /proc/sys/net/ipv4/tcp_congestion_control 2>/dev/null || true
    tune_wifi_netdev wlan0
    tune_wifi_netdev p2p0
    # 首次设置完成并息屏后再补齐尚未 speed 编译的系统界面；已为 speed 时直接跳过，
    # 避免在 ZygiskNext/LSPosed dex2oat hook 下每次重启反复触发 440 MB 后台重编译（HyperOS 4 桌面为原生进程无 dex）。
    (
      while true; do
        sleep 15
        setup_done=$(/system/bin/nsenter -t 1 -m -- /system/bin/cmd settings get secure user_setup_complete 2>/dev/null)
        bl_idle=$(cat /sys/class/backlight/ktz8866-backlight/bl_power 2>/dev/null)
        if [ "$setup_done" = "1" ] && [ -n "$bl_idle" ] && [ "$bl_idle" != "0" ]; then
          break
        fi
      done
      for pkg in com.android.systemui com.android.settings miui.systemui.plugin; do
        bl_now=$(cat /sys/class/backlight/ktz8866-backlight/bl_power 2>/dev/null)
        [ -n "$bl_now" ] && [ "$bl_now" != "0" ] || break
        if /system/bin/nsenter -t 1 -m -- /system/bin/dumpsys package "$pkg" 2>/dev/null | grep -q 'status=speed'; then
          continue
        fi
        /system/bin/nsenter -t 1 -m -- /system/bin/cmd package compile --primary-dex -m speed -p PRIORITY_BACKGROUND "$pkg" >/dev/null 2>&1 || logk "idle dexopt failed: $pkg"
      done
    ) &
    logk "locked SurfaceFlinger activeConfig=0 (120Hz), initialized fast animation/blur, disabled aicr, and tuned Wi-Fi (tx=off, rps=fe, cc=cubic, ps=off)"
  fi
  # 常驻守护 kswapd 空闲页水位 (防 Mimd/SmartPower 改回 1 触发 1.4s Gralloc 同步回收卡顿) 并随屏幕开关切换 CPU/GPU/UFS 保底频率
  if [ "$BOOT_TUNED" -eq 1 ]; then
    [ "$(cat /proc/sys/vm/watermark_scale_factor 2>/dev/null)" != "300" ] && echo 300 > /proc/sys/vm/watermark_scale_factor 2>/dev/null || true
    [ "$(cat /proc/sys/vm/min_free_kbytes 2>/dev/null)" != "65536" ] && echo 65536 > /proc/sys/vm/min_free_kbytes 2>/dev/null || true
    [ "$(cat /proc/sys/vm/page-cluster 2>/dev/null)" != "0" ] && echo 0 > /proc/sys/vm/page-cluster 2>/dev/null || true
    [ "$(cat /sys/kernel/mm/lru_gen/min_ttl_ms 2>/dev/null)" != "1000" ] && echo 1000 > /sys/kernel/mm/lru_gen/min_ttl_ms 2>/dev/null || true
    [ "$(cat /proc/sys/net/ipv4/tcp_congestion_control 2>/dev/null)" != "cubic" ] && echo cubic > /proc/sys/net/ipv4/tcp_congestion_control 2>/dev/null || true
    blp=$(cat /sys/class/backlight/ktz8866-backlight/bl_power 2>/dev/null)
    if [ "$blp" = "0" ] && [ "$SCREEN_PERF_STATE" != "active" ]; then
      apply_perf_floors active
      run_iw dev wlan0 set power_save off || true
      # 仅在息屏期间已有连接异常丢失时兜底补扫，
      # 正常 WoW s2idle 会保持关联不触发此分支，不主动切换网络。
      if [ -n "$WIFI_IDLE_DROPS" ] &&
         [ "$(cat /sys/class/net/wlan0/carrier_down_count 2>/dev/null)" -gt "$WIFI_IDLE_DROPS" ] 2>/dev/null; then
        # 息屏轮询本身最多延迟四秒，锁屏只亮约十秒。首轮关联优先。
        WIFI_RESCAN_TICK=5
      fi
      SCREEN_PERF_STATE="active"
    elif [ -n "$blp" ] && [ "$blp" != "0" ] && [ "$SCREEN_PERF_STATE" != "idle" ]; then
      WIFI_RESCAN_TICK=0
      WIFI_IDLE_DROPS=
      WIFI_SCAN_DROPS=
      WIFI_SCAN_RETRY=0
      WIFI_SCAN_SUSPENDS=
      WIFI_SCAN_AFTER=0
      WIFI_SCAN_WINDOW_END=0
      WIFI_IDLE_SUPPLICANT=$(getprop init.svc_debug_pid.wpa_supplicant)
      supplicant=$WIFI_IDLE_SUPPLICANT
      apply_perf_floors idle
      run_iw dev wlan0 set power_save on || true
      SCREEN_PERF_STATE="idle"
    fi
    if [ "$SCREEN_PERF_STATE" = idle ]; then
      # Wi-Fi 重开后框架重置 PNO，即使 wlan0 的 ifindex 没变。仅在新进程就绪后补扫一次。
      if [ "$supplicant" != "$WIFI_IDLE_SUPPLICANT" ]; then
        WIFI_IDLE_SUPPLICANT=$supplicant
        WIFI_IDLE_DROPS=
        WIFI_SCAN_DROPS=
        WIFI_SCAN_RETRY=0
        WIFI_SCAN_SUSPENDS=
        # 服务异常重启时框架未必重置开关，不能丢弃本轮亮屏恢复责任。
        if [ -n "$supplicant" ] && { pause_unavailable_pno || [ "$WIFI_PNO_PAUSED" = 1 ]; } &&
           [ "$(cat /sys/class/net/wlan0/carrier 2>/dev/null)" = 0 ]; then
          request_wifi_scan
        fi
      fi
      carrier=$(cat /sys/class/net/wlan0/carrier 2>/dev/null)
      if [ "$carrier" = 1 ]; then
        # 息屏时可能仍在关联。首次观察到连接时再记录基线并检查 PNO，避免漏掉随后断线。
        if [ -z "$WIFI_IDLE_DROPS" ]; then
          WIFI_IDLE_DROPS=$(cat /sys/class/net/wlan0/carrier_down_count 2>/dev/null)
          [ "$WIFI_PNO_PAUSED" = 1 ] || pause_unavailable_pno
        fi
        WIFI_SCAN_SUSPENDS=
        WIFI_SCAN_RETRY=0
      elif [ "$carrier" = 0 ] && [ "$WIFI_PNO_PAUSED" = 1 ] && [ -n "$supplicant" ] &&
           [ -n "$WIFI_IDLE_DROPS" ] && read -r drops < /sys/class/net/wlan0/carrier_down_count &&
           [ "$drops" -gt "$WIFI_IDLE_DROPS" ] &&
           { [ "$drops" != "$WIFI_SCAN_DROPS" ] || [ "$WIFI_SCAN_RETRY" -gt 0 ]; } &&
           read -r suspends < /sys/power/suspend_stats/success && read -r uptime rest < /proc/uptime; then
        # 连回后再次挂起也会断线。单次断线提供最多 2 次退避重试（首次 8 秒，第二次 25 秒），
        # 覆盖 s2idle 唤醒时首次空扫及 WPA3-SAE 旧 PMKID 被拒(status=53)清缓存后的自动重连；
        # 跨挂起不主动唤醒。
        now=${uptime%%.*}
        if [ "$suspends" = "$WIFI_SCAN_SUSPENDS" ] && [ "$now" -ge "$WIFI_SCAN_AFTER" ]; then
          if [ "$drops" = "$WIFI_SCAN_DROPS" ]; then
            WIFI_SCAN_RETRY=$((WIFI_SCAN_RETRY - 1))
          else
            WIFI_SCAN_RETRY=2
          fi
          WIFI_SCAN_DROPS=$drops
          WIFI_SCAN_AFTER=$((now + 8))
          [ "$WIFI_SCAN_AFTER" -ge "$WIFI_SCAN_WINDOW_END" ] || WIFI_SCAN_AFTER=$WIFI_SCAN_WINDOW_END
          WIFI_SCAN_WINDOW_END=$((now + 25))
          request_wifi_scan
        elif [ "$now" -ge "$WIFI_SCAN_AFTER" ]; then
          # 已有连接丢失且未限频，只缩短下一次确认；如果又挂起则重新确认。
          WIFI_WAIT_SECONDS=1
        fi
        WIFI_SCAN_SUSPENDS=$suspends
      fi
    elif [ "$WIFI_PNO_PAUSED" = 1 ]; then
      if /system/bin/nsenter -t 1 -m -- /system/bin/cmd wifi set-pno-scan enabled >/dev/null 2>&1; then
        WIFI_PNO_PAUSED=0
      fi
    fi
    if [ "$WIFI_RESCAN_TICK" -gt 0 ]; then
      WIFI_RESCAN_TICK=$((WIFI_RESCAN_TICK - 1))
      if [ "$(cat /sys/class/net/wlan0/carrier 2>/dev/null)" != 0 ]; then
        WIFI_RESCAN_TICK=0
      elif [ "$WIFI_RESCAN_TICK" -eq 0 ]; then
        request_wifi_scan
      fi
    fi
  fi
  # 当 WifiManager 将 wlan0 从 DOWN 拉起到 UP 或动态创建 p2p-p2p0-* 时，自动关闭损坏的 TX 硬件校验和卸载、开启多核 RPS 并抑制亮屏省电
  if [ -f /sys/class/net/wlan0/flags ]; then
    ensure_p2p0
    for rq0 in /sys/class/net/wlan*/queues/rx-0/rps_cpus /sys/class/net/p2p*/queues/rx-0/rps_cpus; do
      if [ -f "$rq0" ] && [ "$(cat "$rq0" 2>/dev/null)" != "fe" ]; then
        ifn=${rq0#/sys/class/net/}
        ifn=${ifn%%/queues/*}
        tune_wifi_netdev "$ifn"
      fi
    done
    wflags=$(cat /sys/class/net/wlan0/flags 2>/dev/null)
    case "$wflags" in
      *[13579bBdDfF])
        if [ "$WLAN_WAS_UP" -eq 0 ]; then
          WLAN_WAS_UP=1
          WIFI_PS_TICK=0
          tune_wifi_netdev wlan0
        elif [ "$SCREEN_PERF_STATE" = "active" ]; then
          WIFI_PS_TICK=$((WIFI_PS_TICK + 1))
          if [ "$WIFI_PS_TICK" -ge 15 ]; then
            WIFI_PS_TICK=0
            run_iw dev wlan0 set power_save off || true
          fi
        fi
        ;;
      *)
        WLAN_WAS_UP=0
        ;;
    esac
  fi
done
