#!/system/bin/sh
# 在原系统首次解锁后通过 adb shell sh 运行。版本号只用于拒绝降级，不能代替数据兼容性检查。
target_generation=4
target_profile=k81a-qti-f2fs-a1
stop() {
  echo "停止保数据升级：$1。不要清除凭据或改用清空脚本。" >&2
  exit 1
}

[ "$(getprop ro.product.device)" = elish ] &&
  [ "$(getprop ro.product.model)" = M2105K81AC ] || stop '机型不是 elish Wi-Fi 版'
profile=$(getprop ro.elish618.data_profile)
generation=$(getprop ro.elish618.generation)
if [ -z "$profile" ] && [ -z "$generation" ]; then
  # 只有已知的旧基线没有兼容档案。不能给未知版本默认放行。
  [ "$target_profile" = k81a-qti-f2fs-a1 ] || stop '旧基线与目标数据档案不匹配'
  [ "$(getprop ro.build.version.incremental)" = OS4.0.6.0.XPYCNXM ] &&
    [ "$(uname -r)" = 6.18.32-elish ] || stop '来源不明且缺少数据兼容档案'
else
  [ "$profile" = "$target_profile" ] || stop '数据兼容档案不匹配，需专门迁移方案'
  case "$generation" in ''|*[!0-9]*) stop '版本代数无效' ;; esac
  [ "$generation" -gt 0 ] && [ "$generation" -le "$target_generation" ] || stop '不允许保数据降级'
fi
[ "$(getprop ro.boot.slot_suffix)" = _a ] || stop '不是 A 槽'
[ "$(getprop ro.virtual_ab.enabled)" = true ] &&
  [ "$(getprop ro.boot.dynamic_partitions)" = true ] || stop '不是虚拟 A/B 动态分区布局'
[ "$(getprop sys.boot_completed)" = 1 ] &&
  [ "$(getprop sys.user.0.ce_available)" = true ] || stop '请先在原系统用原密码解锁主用户'

# CE 可用只代表用户已解锁。FBE 也能直接挂载 F2FS，不能把它当成 a1 的未加密布局。
case "$(getprop ro.crypto.state):$(getprop ro.crypto.type)" in
  unsupported:|unencrypted:) ;;
  *) stop '数据加密状态与 a1 档案不符或无法确认，需单独评估迁移' ;;
esac

# 只识别原厂认证链；仅凭系统版本号或解锁属性不能判定历史密钥来源。
for service in elish618_gatekeeper elish618_keymint; do
  [ -z "$(getprop init.svc.$service)" ] || stop '发现旧软件凭据服务定义，无法确认密钥来源'
done
for service in gatekeeperd keystore2; do
  [ "$(getprop init.svc.$service)" = running ] || stop "认证服务未运行：$service"
done

# 服务名可能沿用旧配置。核对 init 当前 PID 和启动路径，不读取密码或密钥内容。
check_provider() {
  pid=$(getprop "init.svc_debug_pid.$1")
  case "$pid" in ''|*[!0-9]*) stop "无法确认认证进程：$1" ;; esac
  program=$(tr '\000' '\n' < "/proc/$pid/cmdline" | head -n 1)
  [ "$program" = "$2" ] && [ "$(getprop init.svc.$1)" = running ] &&
    [ "$(getprop init.svc_debug_pid.$1)" = "$pid" ] || stop "认证服务路径不符或进程不稳定：$1"
}
check_provider vendor.qseecomd /vendor/bin/qseecomd
check_provider elish_keymaster /vendor/bin/hw/android.hardware.keymaster@4.0-service-qti
check_provider elish_gatekeeper /vendor/bin/hw/android.hardware.gatekeeper@1.0-service-qti

# dm-user 也可占用原分区名。a1 的七个只读分区必须直接来自同一物理 super，
# 不能把快照层、其他槽位或仅存在同名链接的布局当作原系统。
super=$(readlink -f /dev/block/by-name/super) || stop '无法识别 super'
[ -b "$super" ] && grep -qx 'PARTNAME=super' "/sys/class/block/${super##*/}/uevent" || stop '无法确认物理 super 分区'
for partition in system system_ext vendor product mi_ext mi_product odm; do
  mapped=$(readlink -f "/dev/block/mapper/${partition}_a") || stop "缺少逻辑分区 ${partition}_a"
  block=/sys/class/block/${mapped##*/}
  [ -b "$mapped" ] && [ "$(cat "$block/dm/name")" = "${partition}_a" ] &&
    [ "$(ls -1 "$block/slaves")" = "${super##*/}" ] || stop "${partition}_a 未直接映射到 super，请检查更新快照"
  mountpoint=/$partition
  [ "$partition" != system ] || mountpoint=/
  awk -v dev="$mapped" -v path="$mountpoint" '$1 == dev && $2 == path && $3 == "erofs" {found=1} END {exit !found}' /proc/mounts ||
    stop "${partition}_a 未按 a1 布局挂载"
done

userdata=$(readlink -f /dev/block/by-name/userdata) || stop '无法识别 userdata'
awk -v dev="$userdata" '$1 == dev && $2 == "/data" && $3 == "f2fs" {found=1} END {exit !found}' /proc/mounts ||
  stop '未识别到直接挂载的 F2FS 数据分区'
awk '$1 == "/dev/block/by-name/metadata" && $2 == "/metadata" && $3 == "ext4" {found=1} END {exit !found}' /proc/mounts ||
  stop 'metadata 挂载布局不兼容'
mapping=$(ls /dev/block/mapper) || stop '无法读取逻辑分区列表'
# 部分版本只在内核 dm 名称中保留快照依赖，普通 ADB 用户不能读取 /metadata/ota。
if [ -r /sys/block/dm-0/dm/name ]; then
  mapping="$mapping
$(cat /sys/block/dm-*/dm/name)" || stop '无法读取设备映射名称'
fi
# libsnapshot 的 dm-user 快照可沿用分区原名，额外的源设备才带 -src 或 -base。
for name in $mapping; do
  case "$name" in
    *-cow|*-cow-*|*-snapshot|*-snapshot-*|*_[ab]-base|*_[ab]-src) stop '发现系统更新快照' ;;
  esac
done
# 当前基线不带 bootctl；提供它的新系统还须由 Boot Control HAL 确认空闲。
if [ -x /system/bin/bootctl ]; then
  merge=$(/system/bin/bootctl get-snapshot-merge-status) || stop '不能查询系统更新合并状态'
  [ "$merge" = none ] || stop '系统更新合并状态不是空闲'
fi
echo '基础检查通过。仍须确认是本项目原厂认证版、无更新合并、应用可正常解锁并已完成备份。'
echo '这不是密钥迁移或全部应用密钥兼容保证。未进行刷写。'
# 主机同时检查 ADB 退出状态和末行；空输入或中途截断的 sh 也可能退出 0。
echo ELISH_KEEP_DATA_CHECK_OK
