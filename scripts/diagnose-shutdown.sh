#!/system/bin/sh
# 在平板端筛选后再输出；无需 root，不传输原始应用事件或设备标识。
set -o pipefail
if [ "$(getprop ro.product.device)" != elish ]; then
    echo '仅用于 elish，请检查 ADB 目标。' >&2
    exit 1
fi

printf 'elish %s %s uptime_s=%s\n' "$(getprop ro.build.version.incremental)" "$(uname -r)" "$(cut -d' ' -f1 /proc/uptime)"
for prop in ro.boot.bootreason sys.boot.reason sys.boot.reason.last; do
    reason=$(getprop "$prop")
    case "$reason" in
        bootloader|reboot|reboot,bootloader|shutdown|shutdown,battery|shutdown,thermal|kernel_panic|watchdog|cold|hard|warm|recovery) ;;
        *) reason=other_or_unknown ;;
    esac
    echo "$prop=$reason"
done

# sysfs 计数仅覆盖本次启动，不能归到上次重启前。最后一个 errno 可能是历史值。
for field in success fail failed_freeze failed_prepare failed_suspend failed_suspend_late \
             failed_suspend_noirq failed_resume_noirq failed_resume_early failed_resume; do
    file=/sys/power/suspend_stats/$field
    [ -r "$file" ] && printf 'current_suspend.%s=%s\n' "$field" "$(cat "$file")"
done
dumpsys suspend_control_internal | awk '
    /^(suspend attempts|failed suspends): [0-9]+$/ ||
    /^(total suspend time|suspend overhead|failed suspend overhead): [0-9]+ ms$/ { print "current_control:", $0 }
' || echo 'current_control: unavailable'
# IRQ 编号只在本次启动有效，不能用于解释 pstore 中上次启动的编号。
resume=/sys/kernel/wakeup_reasons/last_resume_reason
if [ -r "$resume" ]; then
    while read -r irq rest; do
        case "$irq" in ''|*[!0-9]*) continue ;; esac
        action=$(cat "/sys/kernel/irq/$irq/actions" 2>/dev/null)
        case "$action" in pm8xxx_rtc_alarm|qpnp_rtc_alarm|pwrkey|dwc3) ;; *) action=other_or_unknown ;; esac
        echo "current_last_wake: irq=$irq action=$action"
    done < "$resume"
fi
if [ -r /sys/kernel/wakeup_reasons/last_suspend_time ]; then
    awk 'NF == 2 {print "current_last_attempt: overhead_s=" $1, "asleep_s=" $2}' /sys/kernel/wakeup_reasons/last_suspend_time
fi

# 按进程区分桌面自行退出和系统重启。旧进程的记录可能已轮转，不输出组件内容或错误原文。
logcat -b events -b main -d -v threadtime -s am_proc_start:I am_proc_died:I am_kill:I flutter:V | awk '
    $6 == "am_proc_start:" || $6 == "am_proc_died:" || $6 == "am_kill:" {
        split($7, event, ",")
        pid = event[2]
        if (pid !~ /^[0-9]+$/) next
        if ($6 == "am_proc_start:") delete home[pid]
        package = ($6 == "am_proc_start:") ? event[4] : event[3]
        if (package != "com.miui.home") next
        if ($6 == "am_proc_start:") home[pid] = 1
        if ($6 == "am_proc_died:") delete home[pid]
        print "current_home:", $1, $2, "pid=" pid, $6
        next
    }
    ($3 in home) && $6 == "flutter" {
        kind = ""
        if (/_bindWidget appWidgetId=[0-9]+/) kind = "widget_bound"
        else if (/hostView MISS id=null/) kind = "missing_widget_id"
        else if (/Null check operator used on a null value/) kind = "null_error"
        else if (/SafeRescueParty.*ErrorWidget/) kind = "error_widget"
        if (kind) print "current_home:", $1, $2, "pid=" $3, kind
    }
' || echo 'current_home: unavailable'

# 只输出合成服务的纹理描述，避免把其他应用的崩溃内容、内存地址带出设备。
logcat -b crash -d -v threadtime -s DEBUG:F | awk '
    /Cmdline: / { compositor[$3] = ($0 ~ /Cmdline: \/system\/bin\/surfaceflinger$/); next }
    compositor[$3] && /Abort message: .*Failed to create a valid texture/ {
        if (!match($0, /\[[0-9]+,[0-9]+\] isProtected:[01] isWriteable:[01] format:[0-9]+/)) next
        desc = substr($0, RSTART, RLENGTH)
        format = desc
        sub(/^.*format:/, "", format)
        kind = format == 5 ? "BGRA_8888" : (format == 842094169 ? "YV12" : "other")
        print "current_sf_abort:", $1, $2, kind, desc
        delete compositor[$3]
    }
' || echo 'current_sf_abort: unavailable'

# DropBox 通常只保留内核日志末尾，可能丢失最初的 powerctl 请求。
# 按出现顺序取首个起因；退出阶段 vold 等服务的失败不能倒推为重启原因。
console=/sys/fs/pstore/console-ramoops-0
if [ -r "$console" ]; then
    awk '
        !cause && /init: Received sys.powerctl=/ {
            cause = "powerctl_other"
            if (/shutdown,battery/) cause = "battery"
            else if (/shutdown,thermal/) cause = "thermal"
            else if (/reboot,bootloader/) cause = "request_bootloader"
            else if (/powerctl=.shutdown/) cause = "request_shutdown"
            else if (/powerctl=.reboot/) cause = "request_reboot"
        }
        !cause && /init: Service .*reboot_on_failure.*failed, shutting down system/ { cause = "init_service_failure" }
        !cause && /Kernel panic -/ { cause = "panic" }
        /reboot: Power down/ { ending = "power_down" }
        /reboot: Restarting system/ { ending = "reboot" }
        /Kernel panic -/ { ending = "panic" }
        /FD cleared on reread/ { cleared++ }
        # 两侧分别保留最后一次临界上报。计数是查询次数，不是独立的关机次数。
        match($0, /FD critical cell=bq27z561-[01] soc=-?[0-9]+ verify=(asserted|error|skipped) err=-?[0-9]+/) {
            record = substr($0, RSTART, RLENGTH)
            cell = (record ~ /cell=bq27z561-1 /) ? 1 : 0
            last[cell] = record
            reports[cell]++
        }
        /gauge read 0x[0-9a-f]+: -[0-9]+/ { errors++ }
        /geni_i2c 884000.i2c: error turning SE resources:-13/ { bus_errors++ }
        /PM: late suspend of devices failed/ { late_errors++ }
        /gadget reconnect reset failed:/ { usb_reset++ }
        /gadget reconnect start failed:/ { usb_start++ }
        /dwc3.*failed to (config endpoints|enable ep0)/ { usb_ep0++ }
        /PM: suspend entry/ { in_suspend = 1; stage = ""; entries++ }
        in_suspend && match($0, /elish_stage=[a-z_]+ boot_ms=[0-9]+ irq=[0-9]+/) {
            stage = substr($0, RSTART, RLENGTH)
        }
        /PM: suspend exit/ { in_suspend = 0 }
        END {
            if (in_suspend) print "previous_console: last_attempt=" entries, (stage ? stage : "stage_unknown")
            for (cell = 0; cell < 2; cell++)
                if (reports[cell]) print "previous_console:", last[cell], "reports=" reports[cell]
            print "previous_console: first=" (cause ? cause : "unknown"), "end=" (ending ? ending : "unknown"),
                  "fd_cleared=" cleared+0, "gauge_read_errors=" errors+0
            print "previous_console: i2c15_pm_errors=" bus_errors+0, "late_failures=" late_errors+0,
                  "unmatched_suspend_entry=" in_suspend+0
            print "previous_console: usb_reset_errors=" usb_reset+0, "usb_start_errors=" usb_start+0,
                  "usb_ep0_errors=" usb_ep0+0
        }
    ' "$console" || exit 1
else
    echo 'previous_console: unavailable'
fi

# 只取框架电池事件，不导出其他日志。零电量本身不是故障：区分同时失去电压和温度的样本。
logcat -b events -d -v epoch -s battery_level:I | awk '
    /battery_level: *\[[0-9]+,[0-9]+,-?[0-9]+\]/ && $1 ~ /^[0-9]+\.[0-9]+$/ {
        stamp = $1
        sub(/^.*battery_level: *\[/, "", $0)
        sub(/\].*$/, "", $0)
        split($0, fields, ",")
        level = fields[1] + 0
        volt = fields[2] + 0
        if (!level && !volt && fields[3] + 0 == 0) {
            if (!missing) {
                missing = 1
                count++
                print "battery_events:", stamp, "zero_triplet previous_level=" (known ? last : "unknown")
            }
        } else if (volt > 0) {
            if (missing) print "battery_events:", stamp, "voltage_returned level=" level
            missing = 0
            last = level
            known = 1
        }
        samples++
    }
    END { print "battery_events: samples=" samples+0, "zero_triplet_runs=" count+0 }
' || echo 'battery_events: unavailable'

# batterystats 是增量记录。START/RESET 后不得跨启动补值，也不把一次正常关机当作崩溃。
dumpsys batterystats --history | awk '
    $3 == "START" || $3 ~ /^RESET:/ { sample = ""; fields = ""; next }
    $3 == "SHUTDOWN" {
        print $1, $2, "SHUTDOWN", (sample ? "last_sample=" sample fields : "no_sample")
        count++; sample = ""; fields = ""; next
    }
    $1 ~ /^[0-9][0-9]-[0-9][0-9]$/ && $3 ~ /^[0-9][0-9][0-9]$/ {
        values = ""
        for (idx = 4; idx <= NF; idx++)
            if ($idx ~ /^(volt|charge|temp)=-?[0-9]+$/ || $idx ~ /^(status|health|plug)=[a-z_-]+$/)
                values = values " " $idx
        if (values != "") { sample = $1 " " $2 " level=" $3; fields = values }
    }
    END { if (!count) print "SHUTDOWN: no records available" }
' || exit 1

# 只输出已知结束标记。没有日志可能是被轮转或断电，不代表正常退出。
dumpsys dropbox --print SYSTEM_LAST_KMSG | awk '
    $1 ~ /^[0-9]+-[0-9]+-[0-9]+$/ && $3 == "SYSTEM_LAST_KMSG" {
        if (stamp) print stamp, result
        stamp = $1 " " $2; result = "no_end_marker"; next
    }
    /Kernel panic -/ { result = "panic" }
    /reboot: Power down/ { result = "power_down" }
    /reboot: Restarting system/ { result = /bootloader/ ? "reboot_to_bootloader" : "reboot" }
    END { if (stamp) print stamp, result; else print "SYSTEM_LAST_KMSG: no records available" }
' || exit 1
dumpsys dropbox | awk '$3 ~ /^(SYSTEM_RESTART|system_server_crash|system_server_watchdog|system_server_native_crash)$/ { print $1, $2, $3 }'
