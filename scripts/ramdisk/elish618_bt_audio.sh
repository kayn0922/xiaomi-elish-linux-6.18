#!/system/bin/sh
# 蓝牙软件编码 A2DP 配置与兼容修复：
# 1) 默认模式：改写音频策略 XML，主声卡只连机身和模拟耳机，A2DP 与 USB 各走独立 HAL。
# 2) --disable-offload-stubs：在 APEX 挂载完成且 zygote 分叉 mount namespace 前，
#    对 OS4.0.6.0 libbluetooth_jni.so 执行两处 SHA-256 严格校验的内存修补：
#    a) 跳过仅支持 DSP offload、软件编码实现为空桩的 LHDCv2/v3/v5（A2dpCodecs::init
#       跳转表索引 12/13/19 置 0，与已禁用的 LHDCv1 一致），使软件 A2DP 回落到内置
#       软件编码器（aptX/AAC/SBC），避免 FMQ 写满阻塞播放；
#    b) 补齐 HIDL 路径 ack_stream_started（0x7f85c4）遗漏的 btif_av_cancel_start_suspend_timer
#       调用（将 b 0x7f8654 改为 bl 0x6ba054，与 AIDL 路径保持一致），根除连续播放满 15 秒
#       后触发 btif_av_start_suspend_timer_timeout 强制断开耳机的问题。
if [ "$1" = "--disable-offload-stubs" ]; then
  set -e
  logk() { echo "elish618_bt_audio: $*" > /dev/kmsg 2>/dev/null || true; }
  verify() {
    local sum
    sum=$(sha256sum "$1") && [ "${sum%% *}" = "$2" ]
  }
  case "$(uname -r)" in
    6.*) ;;
    *) exit 0 ;;
  esac
  [ "$(getprop ro.product.device)" = elish ] || exit 0
  [ "$(getprop ro.build.version.incremental)" = OS4.0.6.0.XPYCNXM ] || exit 0
  [ "$(getprop persist.bluetooth.a2dp_offload.disabled)" = true ] || exit 0
  src=/apex/com.android.bt/lib64/libbluetooth_jni.so
  dst=/dev/elish618_ov/libbluetooth_jni.so
  orig_sha=7155b386a180f59bc77430e2f7aa405430d233a9a4487ac036dd0183da3fa1ad
  patched_sha=0a359b62b354c8b6bfeb3de76379e2a0fa4d7eaa76b319828dd153383f85096b
  [ -f "$src" ] || { logk "skip: $src missing"; exit 0; }
  if verify "$src" "$patched_sha"; then
    exit 0
  fi
  if ! verify "$src" "$orig_sha"; then
    logk "skip: libbluetooth_jni.so sha256 mismatch"
    exit 0
  fi
  cp "$src" "$dst"
  printf '\000\000\000\000' | dd of="$dst" bs=1 seek=$((0x14c8d2)) conv=notrunc 2>/dev/null
  printf '\000\000' | dd of="$dst" bs=1 seek=$((0x14c8e0)) conv=notrunc 2>/dev/null
  printf '\244\006\373\227' | dd of="$dst" bs=1 seek=$((0x7f85c4)) conv=notrunc 2>/dev/null
  if ! verify "$dst" "$patched_sha"; then
    rm -f "$dst"
    logk "failed: patched libbluetooth_jni.so sha256 mismatch"
    exit 1
  fi
  chmod 0644 "$dst"
  chown system:system "$dst" 2>/dev/null || true
  chcon u:object_r:system_lib_file:s0 "$dst" 2>/dev/null || true
  mount -o bind "$dst" "$src" 2>/dev/kmsg
  for alt in /apex/com.android.bt@*/lib64/libbluetooth_jni.so; do
    [ -f "$alt" ] || continue
    mount -o bind "$dst" "$alt" 2>/dev/kmsg || true
  done
  logk "patched libbluetooth_jni.so (disabled LHDCv2/v3/v5 offload stubs + fixed HIDL 15s start timer cancel)"
  exit 0
fi

# 保留本机音量曲线。主声卡只连机身和模拟耳机，A2DP 和 USB 各用厂商已有的独立 HAL。
awk '
  # 旧策略的 usb 模块只含附件模式。厂商完整 XML 还提供 USB 声卡和耳麦的双向端口。
  /<module name="usb" / {
    print "        <xi:include href=\"/vendor/etc/usb_audio_policy_configuration.xml\"/>"
    discard = "module"
    next
  }
  discard != "" {
    if (discard == "route" && /\/>/ || index($0, "</" discard ">"))
      discard = ""
    next
  }
  /<module name="primary" / { module = "primary" }
  /<module name="a2dp" / {
    module = "bluetooth"
    sub(/name="a2dp"/, "name=\"bluetooth\"")
    modules++
  }
  /<\/module>/ { module = "" }

  # 机身只有一个 PCM 播放端点。视频与提示音必须先由 AudioFlinger 混音，
  # 不能让 deep_buffer 与 primary 交替向同一声卡写入 20 ms 的音块。
  module == "primary" && /<mixPort name="(deep_buffer|usb_surround_sound|hifi_input|hifi_playback)"/ {
    if ($0 !~ /\/>/) discard = "mixPort"
    next
  }
  module == "primary" && /<devicePort .*type="AUDIO_DEVICE_(OUT_BLUETOOTH_A2DP|(OUT|IN)_USB_)/ {
    if ($0 !~ /\/>/) discard = "devicePort"
    next
  }
  module == "primary" && /<route .*sink="(BT A2DP |USB Device Out|USB Headset Out|usb_surround_sound|hifi_input)/ {
    if ($0 !~ /\/>/) discard = "route"
    next
  }
  module == "primary" && /sources=/ {
    sub(/,deep_buffer,/, ",")
    sub(/,USB Device In,USB Headset In/, "")
  }

  module == "bluetooth" && /<devicePort .*type="AUDIO_DEVICE_OUT_BLUETOOTH_A2DP/ {
    # 软件编码 HAL 接收 PCM，移除旧厂商路径的 LHDC 直通声明。
    sub(/ encodedFormats="[^"]*"/, "")
    ports++
  }
  module == "bluetooth" && /<route .*sink="BT A2DP / { routes++ }
  { print }
  END { if (modules != 1 || ports != 3 || routes != 3 || discard != "") exit 1 }
' "$1" > "$2"
