import {execFileSync} from "node:child_process";
import assert from "node:assert/strict";

const [, , serial, source] = process.argv;
const sources = new Map([
    ["home", "com.miui.home"],
    ["douyin", "com.ss.android.ugc.aweme"],
    ["hongguo", "com.phoenix.read"],
]);
assert(serial && sources.has(source), "用法：node scripts/measure-settings.mjs 设备序列号 home|douyin|hongguo");
function shell(command) {
    return execFileSync("adb", ["-s", serial, "shell", command], {
        encoding: "utf8", maxBuffer: 16 * 1024 * 1024, timeout: 30000,
    }).trim();
}

// 限制在本机原始分辨率的分栏界面；脚本不解锁、不改刷新率、不清空帧历史。
assert.equal(shell("getprop ro.product.device"), "elish");
assert.equal(shell("wm size"), "Physical size: 1600x2560");
assert.equal(shell("cat /sys/power/suspend_stats/success"), "0", "已发生挂起，启动时钟与帧时钟不能直接比较");
const state = shell("dumpsys window | grep -E 'mCurrentFocus=|inputRestricted=|mCurrentRotation='");
assert(state.includes("inputRestricted=false") && state.includes(`${sources.get(source)}/`), "请先解锁并打开指定来源界面");
const rotation = state.match(/mCurrentRotation=(ROTATION_\d+)/)?.[1];
assert(rotation, "无法确认屏幕方向");
const checkSettings = `state=$(dumpsys window | grep -E 'mCurrentFocus=|mCurrentRotation=');
    echo "$state" | grep -Eq 'mCurrentFocus=.*com.android.settings/com.android.settings.(MiuiSettings|Settings[$]WifiSettingsActivity)' &&
    echo "$state" | grep -q 'mCurrentRotation=${rotation}$' || exit 2`;

// 只对同一次启动取相对时间。/proc/uptime 有 10 ms 粒度，出现真实挂起则不能与单调时钟混用。
// 分栏热返回时窗口已显示也可能由转场层拦截手势。等系统报告转场结束，等待计入耗时。
const launch = shell(`stamp=$(date '+%m-%d %T.%3N'); cat /proc/uptime;
    result=$(am start -W -a android.settings.SETTINGS); echo "$result"
    if echo "$result" | grep -q 'LaunchState: HOT'; then
      for attempt in $(seq 1 25); do
        logcat -d -t "$stamp" -s MultiTaskingTransitionObserver:D | grep 'onTransitionFinished::mRunningTransitions = 0' >/dev/null && break
        [ "$attempt" -lt 25 ] || exit 3
        sleep .05
      done
    fi
    ${checkSettings}; cat /proc/uptime; input swipe 380 1240 380 710 310; sleep .18; cat /proc/uptime`);
const [start, touch, end] = [...launch.matchAll(/^(\d+\.\d+) \d+\.\d+$/gm)].map(match => Number(match[1]) * 1e9);
assert(start < touch && touch < end, "缺少启动窗口");
console.log(source, rotation, "uptime_s", start / 1e9, "触摸前_ms", Math.round((touch - start) / 1e6), launch.split("\n").filter(line => /^(LaunchState|TotalTime|WaitTime):/.test(line)));

function frameStats(packageName) {
    const frames = [];
    let window = "", fields;
    for (const line of shell(`dumpsys gfxinfo ${packageName} framestats`).split("\n")) {
        if (line.startsWith("Window: ")) window = line.slice(8);
        if (line.startsWith("Flags,")) fields = line.split(",");
        if (!fields || !/^\d+,/.test(line)) continue;
        const values = line.split(",").map(Number);
        const read = name => values[fields.indexOf(name)];
        const vsync = read("IntendedVsync"), complete = read("FrameCompleted");
        if (vsync < start || vsync > end || complete <= vsync || complete >= 1e18) continue;
        frames.push({window, vsync, duration: (complete - vsync) / 1e6,
            stages: [vsync, read("HandleInputStart"), read("PerformTraversalsStart"),
                read("DrawStart"), read("SyncQueued"), read("SyncStart"), complete],
            input: read("InputEventId"), present: read("DisplayPresentTime")});
    }
    console.log(packageName, "样本", frames.length, "最长帧_ms", frames.length ? Math.max(...frames.map(frame => frame.duration)).toFixed(2) : "无数据");
    // 两个分栏可能共享同一次 vsync。这里按窗口报告，不能把两段遍历相加或将末段全算成 GPU 时间。
    const longest = frames.reduce((best, frame) => !best || frame.duration > best.duration ? frame : best, null);
    if (longest) {
        const {stages} = longest;
        const intervals = stages.slice(1).map((time, index) => (time - stages[index]) / 1e6);
        console.log("最长帧窗口", longest.window.split("/").at(-1), "起点_ns", longest.vsync,
            "输入处理前/输入与动画/遍历/绘制/同步排队/同步至完成_ms",
            intervals.every(value => value >= 0) ? intervals.map(value => value.toFixed(2)) : "时间戳不完整");
    }
    return frames;
}
const frames = frameStats("com.android.settings");
frameStats("com.android.systemui");
function receivedGesture(since, until) {
    const events = shell("logcat -d -s MIUIInput:I | grep 'ViewRootImpl.*MiuiSettings' | tail -2");
    const down = Number(events.match(/action=ACTION_DOWN,.*?eventTime=(\d+)/)?.[1]) * 1e6;
    const release = events.match(/action=ACTION_UP,.*?eventTime=(\d+), downTime=(\d+).*moveCount:(\d+)/);
    const up = Number(release?.[1]) * 1e6;
    assert(down >= since && up > down && up <= until && Number(release[2]) * 1e6 === down, "本次手势未确认到达设置主窗口");
    return {down, up, moves: Number(release[3])};
}
const {down, up} = receivedGesture(touch, end);
const presented = frames.filter(frame => frame.window.endsWith(".MiuiSettings") && frame.input &&
    frame.vsync >= down && frame.present > frame.vsync && frame.present < end).map(frame => frame.present);
console.log("启动到首次输入送显_ms", presented.length ? ((Math.min(...presented) - start) / 1e6).toFixed(1) : "无数据", "手势_ms", (up - down) / 1e6);

// 连续滚动使用合成器实测送显时间，保留慢帧；不能把视频源帧率或应用绘制耗时当作显示间隔。
for (const direction of ["down", "up", "down"]) {
    const layer = shell("dumpsys SurfaceFlinger --list").match(/VRI-com\.android\.settings\/com\.android\.settings\.MiuiSettings#\d+/)?.[0];
    assert(layer, "设置图层缺失");
    const gesture = direction === "up" ? "380 1320 380 360" : "380 360 380 1320";
    const [clock, finish, period, ...lines] = shell(`${checkSettings}; cat /proc/uptime; input swipe ${gesture} 900; sleep .08; cat /proc/uptime; dumpsys SurfaceFlinger --latency ${layer}`).split("\n");
    // 只统计真正按住的 900 ms，排除命令启动、上次惯性及本次抬手后的尾帧。
    const motion = receivedGesture(parseFloat(clock) * 1e9, parseFloat(finish) * 1e9);
    const times = lines.map(line => Number(line.trim().split(/\s+/)[1])).filter(time => time >= motion.down && time <= motion.up);
    assert(times.length > 1 && times.at(-1) - times[0] >= 750e6, "送显记录不足 750 ms，不能代表整次滚动");
    const gaps = times.slice(1).map((time, index) => (time - times[index]) / 1e6).filter(gap => gap > 0).sort((left, right) => left - right);
    console.log(direction, "周期_ns", period, "移动事件", motion.moves, "间隔数", gaps.length, "P50/P95/最大_ms", [0.5, 0.95, 1].map(quantile => gaps[Math.ceil(gaps.length * quantile) - 1]?.toFixed(2) ?? "无数据"));
}
