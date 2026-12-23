#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/system_properties.h>
#include <time.h>
#include <unistd.h>

struct snapshot {
    const char *previous;
    uint32_t serial;
    int changed;
};

static void read_pid(void *cookie, const char *name, const char *value, uint32_t serial)
{
    struct snapshot *state = cookie;
    state->serial = serial;
    state->changed = strcmp(value, state->previous) != 0;
}

int main(int argc, char **argv)
{
    if (argc != 2 && argc != 3) return 1;
    const char *key = "init.svc_debug_pid.wpa_supplicant";
    const prop_info *property = __system_property_find(key);
    if (!property) return 1;

    // 同一快照读取值和序号，避免在检查与等待之间漏掉无线服务重启。
    struct snapshot state = {.previous = argv[1]};
    __system_property_read_callback(property, read_pid, &state);
    if (!state.changed) {
        // 只有守护进程确认需要复查掉线时才缩短等待；普通息屏仍为四秒。
        const int confirm = argc == 3 && !strcmp(argv[2], "1");
        const struct timespec timeout = {.tv_sec = confirm ? 1 : 4};
        uint32_t next;
        __system_property_wait(property, state.serial, &next, &timeout);
    }

    // init 发布 PID 早于框架开放扫描。仅新进程启动时等待接口准备，不持有唤醒锁。
    char value[PROP_VALUE_MAX];
    if (__system_property_get(key, value) > 0 && strcmp(value, argv[1])) {
        usleep(500000);
        __system_property_get(key, value);
    }
    puts(value);
    return 0;
}
