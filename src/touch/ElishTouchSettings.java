import android.app.ActivityManager;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.os.FileObserver;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;

import java.io.BufferedReader;
import java.io.File;
import java.io.IOException;
import java.io.InputStreamReader;
import java.lang.reflect.Method;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.concurrent.TimeUnit;

/** 仅同步当前用户的唤醒开关，面板与触控时序由内核 DRM 管理。 */
public final class ElishTouchSettings {
    private static final String TAG = "ElishTouchSettings";
    private static final String SETTING = "double_tap_to_wake";
    private static final String SECURE_SETTINGS_FILE = "settings_secure.xml";
    private static final Path WAKEUP = Path.of("/sys/bus/spi/devices/spi4.0/power/wakeup");
    private static final long QUERY_TIMEOUT_SECONDS = 5L;

    public static void main(String[] args) {
        Looper.prepare();
        try {
            Class<?> activityThread = Class.forName("android.app.ActivityThread");
            Object thread = activityThread.getMethod("systemMain").invoke(null);
            Context context = (Context) activityThread.getMethod("getSystemContext").invoke(thread);
            Handler handler = new Handler(Looper.myLooper());
            Runnable sync = () -> {
                try {
                    Process query = new ProcessBuilder("/system/bin/settings", "--user", "current",
                            "get", "secure", SETTING).start();
                    String value;
                    try (BufferedReader input = new BufferedReader(new InputStreamReader(query.getInputStream()))) {
                        value = input.readLine();
                    }
                    if (!query.waitFor(QUERY_TIMEOUT_SECONDS, TimeUnit.SECONDS)) {
                        query.destroyForcibly();
                        throw new IOException("settings query timed out");
                    }
                    if (query.exitValue() != 0) throw new IOException("settings query failed");
                    String trimmed = value == null ? "" : value.trim();
                    String desired;
                    if ("1".equals(trimmed)) {
                        desired = "enabled";
                    } else if ("0".equals(trimmed)) {
                        desired = "disabled";
                    } else {
                        // 非明确 0/1（如 null 或瞬时查询异常）时保留现有 wakeup 状态，避免误关双击亮屏。
                        return;
                    }
                    if (Files.isReadable(WAKEUP) && desired.equals(Files.readString(WAKEUP).trim())) {
                        return;
                    }
                    Files.writeString(WAKEUP, desired,
                            java.nio.file.StandardOpenOption.WRITE);
                } catch (Exception error) {
                    Log.e(TAG, "Could not sync the double-tap setting", error);
                }
            };
            Method currentUser = ActivityManager.class.getMethod("getCurrentUser");
            BroadcastReceiver userSwitch = new BroadcastReceiver() {
                private FileObserver observer;

                @Override
                public void onReceive(Context owner, Intent intent) {
                    try {
                        int userId = (Integer) currentUser.invoke(null);
                        if (observer != null) observer.stopWatching();
                        // init 拉起的进程没有 ActivityManager 应用记录。监控 SettingsProvider
                        // 持久化文件的提交，再使用系统命令读取当前用户的设置值。
                        File userSettings = new File("/data/system/users/" + userId);
                        observer = new FileObserver(userSettings, FileObserver.MOVED_TO | FileObserver.CLOSE_WRITE) {
                            @Override
                            public void onEvent(int event, String path) {
                                if (SECURE_SETTINGS_FILE.equals(path)) {
                                    handler.removeCallbacks(sync);
                                    handler.post(sync);
                                }
                            }
                        };
                        observer.startWatching();
                        sync.run();
                    } catch (ReflectiveOperationException | RuntimeException error) {
                        Log.e(TAG, "Could not watch the double-tap setting", error);
                    }
                }
            };
            context.registerReceiver(userSwitch, new IntentFilter("android.intent.action.USER_SWITCHED"),
                    Context.RECEIVER_EXPORTED);
            userSwitch.onReceive(context, null);
            Looper.loop();
        } catch (Exception error) {
            Log.e(TAG, "Failed to start the touch settings observer", error);
            System.exit(1);
        }
    }
}
