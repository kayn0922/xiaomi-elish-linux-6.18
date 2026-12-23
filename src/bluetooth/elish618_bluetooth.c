#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <poll.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/uio.h>
#include <unistd.h>

#include <android/binder_ibinder.h>
#include <android/binder_parcel.h>
#include <android/binder_status.h>
#include <android/log.h>

/* LLNDK libbinder_ndk.so 导出的进程与 ServiceManager 符号 */
extern void AIBinder_markVintfStability(AIBinder* binder);
extern bool ABinderProcess_setThreadPoolMaxThreadCount(uint32_t numThreads);
extern void ABinderProcess_startThreadPool(void);
extern void ABinderProcess_joinThreadPool(void);
extern binder_status_t AServiceManager_addService(AIBinder* binder, const char* instance);

#define LOG_TAG "elish618_bluetooth"
#define ALOGI(...) __android_log_print(ANDROID_LOG_INFO,  LOG_TAG, __VA_ARGS__)
#define ALOGW(...) __android_log_print(ANDROID_LOG_WARN,  LOG_TAG, __VA_ARGS__)
#define ALOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)

/* Linux Bluetooth HCI UAPI 常量（避免外部内核头依赖） */
#ifndef AF_BLUETOOTH
#define AF_BLUETOOTH 31
#endif
#define BTPROTO_HCI      1
#define HCI_CHANNEL_RAW  0
#define HCI_CHANNEL_USER 1

#define HCIDEVDOWN    _IOW('H', 202, int)
#define HCIGETDEVINFO _IOR('H', 211, int)
#define HCI_UP        0

/* H4 UART / HCI_CHANNEL_USER 包类型前缀 */
#define H4_CMD 0x01
#define H4_ACL 0x02
#define H4_SCO 0x03
#define H4_EVT 0x04
#define H4_ISO 0x05

struct sockaddr_hci {
    sa_family_t    hci_family;
    unsigned short hci_dev;
    unsigned short hci_channel;
};

struct hci_dev_stats_uapi {
    uint32_t err_rx, err_tx, cmd_tx, evt_rx, acl_tx, acl_rx, sco_tx, sco_rx, byte_rx, byte_tx;
};

struct hci_dev_info_uapi {
    uint16_t dev_id;
    char     name[8];
    uint8_t  bdaddr[6];
    uint32_t flags;
    uint8_t  type;
    uint8_t  features[8];
    uint32_t pkt_type;
    uint32_t link_policy;
    uint32_t link_mode;
    uint16_t acl_mtu;
    uint16_t acl_pkts;
    uint16_t sco_mtu;
    uint16_t sco_pkts;
    struct hci_dev_stats_uapi stat;
};

/*
 * AIDL android.hardware.bluetooth.IBluetoothHci V1 协议定义
 * 已与 /apex/com.android.bt/lib64/libbluetooth_jni.so 反汇编逐项核对一致：
 * 方法按字母序分配事务号，全部为同步调用 (flags = 0)。
 */
static const char* kHciDescriptor = "android.hardware.bluetooth.IBluetoothHci";
static const char* kHciInstance   = "android.hardware.bluetooth.IBluetoothHci/default";
static const char* kCbDescriptor  = "android.hardware.bluetooth.IBluetoothHciCallbacks";
static const char* kIfaceHash     = "1ce66c3f521da97079f169b56452be7371c4a61f";
static const int32_t kIfaceVer    = 1;

/*
 * HyperOS 4 蓝牙协议栈在连接任意 HID 外设（蓝牙键盘/鼠标/手柄）时，
 * bta_hh_co_open() 会在 BT Service Call 回调线程同步调用
 * AServiceManager_waitForService("vendor.xiaomi.hw.touchfeature.ITouchFeature/default")。
 * elish 原厂 vendor 仅带旧版 HIDL 1.0，缺少此 AIDL 服务会导致蓝牙回调线程永久死锁，
 * 既无法创建 /dev/uhid 输入设备也无法继续扫描。此处按 vendor.xiaomi.hw.touchfeature-V1-ndk.so
 * 精确事务号提供无阻塞 V1 兼容桩。
 */
static const char* kTfDescriptor = "vendor.xiaomi.hw.touchfeature.ITouchFeature";
static const char* kTfInstance   = "vendor.xiaomi.hw.touchfeature.ITouchFeature/default";
static const char* kTfIfaceHash  = "734e11ac1aabda7e8d55c6a8d162630186d35915";
static const int32_t kTfIfaceVer = 1;

enum {
    TX_CLOSE                 = FIRST_CALL_TRANSACTION + 0, /* 1 */
    TX_INITIALIZE            = FIRST_CALL_TRANSACTION + 1, /* 2 */
    TX_SEND_ACL_DATA         = FIRST_CALL_TRANSACTION + 2, /* 3 */
    TX_SEND_HCI_COMMAND      = FIRST_CALL_TRANSACTION + 3, /* 4 */
    TX_SEND_ISO_DATA         = FIRST_CALL_TRANSACTION + 4, /* 5 */
    TX_SEND_SCO_DATA         = FIRST_CALL_TRANSACTION + 5, /* 6 */
    TX_GET_INTERFACE_HASH    = FIRST_CALL_TRANSACTION + 16777213,
    TX_GET_INTERFACE_VERSION = FIRST_CALL_TRANSACTION + 16777214,
};

enum {
    CB_ACL_DATA_RECEIVED       = FIRST_CALL_TRANSACTION + 0, /* 1 */
    CB_HCI_EVENT_RECEIVED      = FIRST_CALL_TRANSACTION + 1, /* 2 */
    CB_INITIALIZATION_COMPLETE = FIRST_CALL_TRANSACTION + 2, /* 3 */
    CB_ISO_DATA_RECEIVED       = FIRST_CALL_TRANSACTION + 3, /* 4 */
    CB_SCO_DATA_RECEIVED       = FIRST_CALL_TRANSACTION + 4, /* 5 */
};

enum {
    BT_STATUS_SUCCESS                   = 0,
    BT_STATUS_ALREADY_INITIALIZED       = 1,
    BT_STATUS_UNABLE_TO_OPEN_INTERFACE  = 2,
    BT_STATUS_HARDWARE_INIT_ERROR       = 3,
    BT_STATUS_UNKNOWN                   = 4,
};

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static AIBinder_Class* g_hci_class = NULL;
static AIBinder_Class* g_cb_class  = NULL;
static AIBinder_Class* g_tf_class  = NULL;
static AIBinder_DeathRecipient* g_death_recipient = NULL;

static int       g_bt_fd     = -1;
static int       g_wake_efd  = -1;
static AIBinder* g_cb_binder = NULL;
static pthread_t g_rx_thread;
static bool      g_rx_running = false;

typedef struct byte_vec {
    uint8_t* data;
    int32_t  len;
} byte_vec_t;

static bool byte_vec_alloc(void* arrayData, int32_t length, int8_t** outBuffer) {
    byte_vec_t* v = (byte_vec_t*)arrayData;
    v->data = NULL;
    v->len = 0;
    if (length < 0 || length > 65536) return false;
    if (length == 0) {
        *outBuffer = NULL;
        return true;
    }
    v->data = (uint8_t*)malloc((size_t)length);
    if (!v->data) return false;
    v->len = length;
    *outBuffer = (int8_t*)v->data;
    return true;
}

static void unblock_bluetooth_rfkill(void) {
    DIR* d = opendir("/sys/class/rfkill");
    if (!d) return;
    struct dirent* de;
    while ((de = readdir(d)) != NULL) {
        if (strncmp(de->d_name, "rfkill", 6) != 0) continue;
        char tpath[256], spath[256], tbuf[32] = {0};
        snprintf(tpath, sizeof(tpath), "/sys/class/rfkill/%s/type", de->d_name);
        int tfd = open(tpath, O_RDONLY | O_CLOEXEC);
        if (tfd >= 0) {
            ssize_t n = read(tfd, tbuf, sizeof(tbuf) - 1);
            close(tfd);
            if (n > 0 && strncmp(tbuf, "bluetooth", 9) == 0) {
                snprintf(spath, sizeof(spath), "/sys/class/rfkill/%s/state", de->d_name);
                int sfd = open(spath, O_WRONLY | O_CLOEXEC);
                if (sfd >= 0) {
                    (void)write(sfd, "1", 1);
                    close(sfd);
                }
            }
        }
    }
    closedir(d);
}

/* 打开 Linux hci0 的独占 HCI_CHANNEL_USER 通道（自动触发内核 btqca 固件下载） */
static int open_hci_user_channel(void) {
    unblock_bluetooth_rfkill();

    int ctl = socket(AF_BLUETOOTH, SOCK_RAW | SOCK_CLOEXEC, BTPROTO_HCI);
    if (ctl < 0) {
        ALOGE("socket(BTPROTO_HCI) failed: %s", strerror(errno));
        return -1;
    }

    struct hci_dev_info_uapi di;
    bool found = false;
    for (int i = 0; i < 80; i++) {
        memset(&di, 0, sizeof(di));
        di.dev_id = 0;
        if (ioctl(ctl, HCIGETDEVINFO, &di) == 0) {
            found = true;
            break;
        }
        usleep(100000);
    }
    if (!found) {
        ALOGE("hci0 not present after 8s");
        close(ctl);
        return -1;
    }

    /* HCI_CHANNEL_USER 要求绑定前 hci0 处于 DOWN 状态 */
    (void)ioctl(ctl, HCIDEVDOWN, 0);
    for (int i = 0; i < 25; i++) {
        memset(&di, 0, sizeof(di));
        di.dev_id = 0;
        if (ioctl(ctl, HCIGETDEVINFO, &di) == 0 && !(di.flags & (1U << HCI_UP))) {
            break;
        }
        (void)ioctl(ctl, HCIDEVDOWN, 0);
        usleep(20000);
    }
    close(ctl);

    int fd = socket(AF_BLUETOOTH, SOCK_RAW | SOCK_CLOEXEC, BTPROTO_HCI);
    if (fd < 0) {
        ALOGE("user socket(BTPROTO_HCI) failed: %s", strerror(errno));
        return -1;
    }

    struct sockaddr_hci addr;
    memset(&addr, 0, sizeof(addr));
    addr.hci_family  = AF_BLUETOOTH;
    addr.hci_dev     = 0;
    addr.hci_channel = HCI_CHANNEL_USER;

    for (int attempt = 0; attempt < 10; attempt++) {
        if (bind(fd, (struct sockaddr*)&addr, sizeof(addr)) == 0) {
            ALOGI("bound hci0 HCI_CHANNEL_USER successfully (fd=%d)", fd);
            return fd;
        }
        ALOGW("bind(HCI_CHANNEL_USER) attempt %d failed: %s", attempt, strerror(errno));
        if (errno != EBUSY && errno != EAGAIN) break;
        usleep(150000);
    }

    close(fd);
    return -1;
}

static void cb_send_init_complete(AIBinder* cb, int32_t status_code) {
    if (!cb) return;
    AParcel* in = NULL;
    AParcel* out = NULL;
    if (AIBinder_prepareTransaction(cb, &in) != STATUS_OK) return;
    AParcel_writeInt32(in, status_code);
    binder_status_t st = AIBinder_transact(cb, CB_INITIALIZATION_COMPLETE, &in, &out, 0);
    if (st == STATUS_OK && out) {
        AStatus* ast = NULL;
        if (AParcel_readStatusHeader(out, &ast) == STATUS_OK && ast) {
            AStatus_delete(ast);
        }
    }
    if (out) AParcel_delete(out);
    if (in)  AParcel_delete(in);
}

static void cb_send_packet(AIBinder* cb, transaction_code_t tx, const uint8_t* payload, int32_t len) {
    if (!cb || len <= 0) return;
    AParcel* in = NULL;
    AParcel* out = NULL;
    if (AIBinder_prepareTransaction(cb, &in) != STATUS_OK) return;
    AParcel_writeByteArray(in, (const int8_t*)payload, len);
    binder_status_t st = AIBinder_transact(cb, tx, &in, &out, 0);
    if (st == STATUS_OK && out) {
        AStatus* ast = NULL;
        if (AParcel_readStatusHeader(out, &ast) == STATUS_OK && ast) {
            AStatus_delete(ast);
        }
    }
    if (out) AParcel_delete(out);
    if (in)  AParcel_delete(in);
}

static int send_h4_packet(uint8_t pkt_type, const uint8_t* data, int32_t len) {
    pthread_mutex_lock(&g_lock);
    int fd = g_bt_fd;
    pthread_mutex_unlock(&g_lock);
    if (fd < 0 || !data || len <= 0) return -1;

    struct iovec iov[2];
    iov[0].iov_base = &pkt_type;
    iov[0].iov_len  = 1;
    iov[1].iov_base = (void*)data;
    iov[1].iov_len  = (size_t)len;

    ssize_t w;
    do {
        w = writev(fd, iov, 2);
    } while (w < 0 && errno == EINTR);
    if (w < 0) {
        ALOGE("writev(type=0x%02x, len=%d) failed: %s", pkt_type, len, strerror(errno));
        return -1;
    }
    return 0;
}

/*
 * DTB 已通过 local-bd-address = [02 50 90 63 00 02] 让内核 btqca 在 qca_setup 阶段写入控制器地址。
 * 此处仅做兜底检查：若 Read_BD_ADDR (0x1009) 仍返回全零或高通未烧录默认地址 (00:00:00:00:5A:AD)，
 * 直接在事件负载中替换为有效本地单播地址，不向运行中的协议栈注入额外 HCI 命令（避免触发 GD waiting_command_ 断言）。
 */
static void maybe_fixup_bdaddr(uint8_t* h4_buf, ssize_t n) {
    if (n < 13 || h4_buf[0] != H4_EVT) return;
    /* Command Complete (0x0e), plen >= 10, opcode = 0x1009 (Read_BD_ADDR), status = 0x00 */
    if (h4_buf[1] != 0x0e || h4_buf[2] < 10) return;
    if (h4_buf[4] != 0x09 || h4_buf[5] != 0x10 || h4_buf[6] != 0x00) return;

    uint8_t* b = &h4_buf[7]; /* Little-endian BD_ADDR */
    bool all_zero = (b[0] | b[1] | b[2] | b[3] | b[4] | b[5]) == 0;
    bool qca_def  = (b[0] == 0xad && b[1] == 0x5a && b[2] == 0x00 &&
                     b[3] == 0x00 && b[4] == 0x00 && b[5] == 0x00);
    if (all_zero || qca_def) {
        const uint8_t local_bd[6] = { 0x02, 0x50, 0x90, 0x63, 0x00, 0x02 };
        memcpy(b, local_bd, 6);
        ALOGI("patched fallback QCA6390 BD_ADDR to 02:00:63:90:50:02");
    } else {
        ALOGI("controller BD_ADDR=%02x:%02x:%02x:%02x:%02x:%02x",
              b[5], b[4], b[3], b[2], b[1], b[0]);
    }
}

static void* bt_rx_loop(void* arg) {
    (void)arg;
    int bt_fd = open_hci_user_channel();

    pthread_mutex_lock(&g_lock);
    AIBinder* cb = g_cb_binder;
    if (cb) AIBinder_incStrong(cb);
    if (bt_fd < 0 || !cb || g_wake_efd < 0) {
        pthread_mutex_unlock(&g_lock);
        if (bt_fd >= 0) close(bt_fd);
        if (cb) {
            cb_send_init_complete(cb, BT_STATUS_UNABLE_TO_OPEN_INTERFACE);
            AIBinder_decStrong(cb);
        }
        return NULL;
    }
    g_bt_fd = bt_fd;
    int wake_fd = g_wake_efd;
    pthread_mutex_unlock(&g_lock);

    cb_send_init_complete(cb, BT_STATUS_SUCCESS);
    AIBinder_decStrong(cb);

    uint8_t buf[65536];
    while (true) {
        struct pollfd pfds[2] = {
            { .fd = bt_fd,   .events = POLLIN, .revents = 0 },
            { .fd = wake_fd, .events = POLLIN, .revents = 0 },
        };
        int pr = poll(pfds, 2, -1);
        if (pr < 0) {
            if (errno == EINTR) continue;
            ALOGE("poll error: %s", strerror(errno));
            break;
        }
        if (pfds[1].revents & (POLLIN | POLLERR | POLLHUP)) {
            break;
        }
        if (pfds[0].revents & (POLLERR | POLLHUP | POLLNVAL)) {
            ALOGW("hci0 user socket hangup/err (revents=0x%x)", pfds[0].revents);
            break;
        }
        if (pfds[0].revents & POLLIN) {
            ssize_t n = read(bt_fd, buf, sizeof(buf));
            if (n <= 1) {
                if (n < 0 && (errno == EINTR || errno == EAGAIN)) continue;
                break;
            }
            maybe_fixup_bdaddr(buf, n);

            pthread_mutex_lock(&g_lock);
            AIBinder* cur_cb = g_cb_binder;
            if (cur_cb) AIBinder_incStrong(cur_cb);
            pthread_mutex_unlock(&g_lock);

            if (cur_cb) {
                switch (buf[0]) {
                case H4_EVT:
                    cb_send_packet(cur_cb, CB_HCI_EVENT_RECEIVED, buf + 1, (int32_t)(n - 1));
                    break;
                case H4_ACL:
                    cb_send_packet(cur_cb, CB_ACL_DATA_RECEIVED, buf + 1, (int32_t)(n - 1));
                    break;
                case H4_SCO:
                    cb_send_packet(cur_cb, CB_SCO_DATA_RECEIVED, buf + 1, (int32_t)(n - 1));
                    break;
                case H4_ISO:
                    cb_send_packet(cur_cb, CB_ISO_DATA_RECEIVED, buf + 1, (int32_t)(n - 1));
                    break;
                default:
                    break;
                }
                AIBinder_decStrong(cur_cb);
            }
        }
    }

    ALOGI("bt_rx_loop exiting");
    return NULL;
}

static void close_session_locked_and_join(void) {
    pthread_mutex_lock(&g_lock);
    bool was_running = g_rx_running;
    pthread_t th     = g_rx_thread;
    int bt_fd        = g_bt_fd;
    int wake_fd      = g_wake_efd;
    AIBinder* cb     = g_cb_binder;

    g_rx_running = false;
    g_bt_fd      = -1;
    g_wake_efd   = -1;
    g_cb_binder  = NULL;
    pthread_mutex_unlock(&g_lock);

    if (wake_fd >= 0) {
        uint64_t one = 1;
        (void)write(wake_fd, &one, sizeof(one));
    }
    if (was_running) {
        pthread_join(th, NULL);
    }
    if (bt_fd >= 0) close(bt_fd);
    if (wake_fd >= 0) close(wake_fd);
    if (cb) {
        AIBinder_unlinkToDeath(cb, g_death_recipient, NULL);
        AIBinder_decStrong(cb);
    }
}

static void on_client_died(void* cookie) {
    (void)cookie;
    ALOGW("Bluetooth stack client died, releasing hci0 user channel");
    close_session_locked_and_join();
}

static void* noop_on_create(void* args) { return args ? args : (void*)0x1; }
static void  noop_on_destroy(void* userData) { (void)userData; }
static binder_status_t noop_on_transact(AIBinder* b, transaction_code_t c, const AParcel* i, AParcel* o) {
    (void)b; (void)c; (void)i; (void)o;
    return STATUS_UNKNOWN_TRANSACTION;
}

static binder_status_t write_ok_header(AParcel* out) {
    AStatus* ok = AStatus_newOk();
    binder_status_t st = AParcel_writeStatusHeader(out, ok);
    AStatus_delete(ok);
    return st;
}

static binder_status_t hci_on_transact(AIBinder* binder, transaction_code_t code,
                                       const AParcel* in, AParcel* out) {
    (void)binder;

    if (code == TX_GET_INTERFACE_VERSION) {
        binder_status_t st = write_ok_header(out);
        if (st != STATUS_OK) return st;
        return AParcel_writeInt32(out, kIfaceVer);
    }
    if (code == TX_GET_INTERFACE_HASH) {
        binder_status_t st = write_ok_header(out);
        if (st != STATUS_OK) return st;
        return AParcel_writeString(out, kIfaceHash, (int32_t)strlen(kIfaceHash));
    }

    switch (code) {
    case TX_CLOSE:
        ALOGI("IBluetoothHci::close()");
        close_session_locked_and_join();
        return write_ok_header(out);

    case TX_INITIALIZE: {
        AIBinder* cb = NULL;
        binder_status_t st = AParcel_readStrongBinder(in, &cb);
        if (st != STATUS_OK || !cb) {
            if (cb) AIBinder_decStrong(cb);
            return STATUS_BAD_VALUE;
        }
        if (!AIBinder_associateClass(cb, g_cb_class)) {
            ALOGE("failed to associate IBluetoothHciCallbacks class");
            AIBinder_decStrong(cb);
            return STATUS_BAD_TYPE;
        }

        pthread_mutex_lock(&g_lock);
        if (g_rx_running) {
            pthread_mutex_unlock(&g_lock);
            ALOGW("IBluetoothHci::initialize() called while already initialized");
            cb_send_init_complete(cb, BT_STATUS_ALREADY_INITIALIZED);
            AIBinder_decStrong(cb);
            return write_ok_header(out);
        }

        int efd = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
        if (efd < 0) {
            pthread_mutex_unlock(&g_lock);
            cb_send_init_complete(cb, BT_STATUS_UNABLE_TO_OPEN_INTERFACE);
            AIBinder_decStrong(cb);
            return write_ok_header(out);
        }

        AIBinder_linkToDeath(cb, g_death_recipient, NULL);
        g_cb_binder  = cb;
        g_wake_efd   = efd;
        g_rx_running = true;

        if (pthread_create(&g_rx_thread, NULL, bt_rx_loop, NULL) != 0) {
            g_rx_running = false;
            g_cb_binder  = NULL;
            g_wake_efd   = -1;
            pthread_mutex_unlock(&g_lock);
            close(efd);
            AIBinder_unlinkToDeath(cb, g_death_recipient, NULL);
            cb_send_init_complete(cb, BT_STATUS_UNABLE_TO_OPEN_INTERFACE);
            AIBinder_decStrong(cb);
            return write_ok_header(out);
        }
        pthread_mutex_unlock(&g_lock);
        ALOGI("IBluetoothHci::initialize() started rx/setup thread");
        return write_ok_header(out);
    }

    case TX_SEND_HCI_COMMAND:
    case TX_SEND_ACL_DATA:
    case TX_SEND_SCO_DATA:
    case TX_SEND_ISO_DATA: {
        byte_vec_t v = { NULL, 0 };
        binder_status_t st = AParcel_readByteArray(in, &v, byte_vec_alloc);
        if (st != STATUS_OK) {
            free(v.data);
            return st;
        }
        uint8_t h4 = H4_CMD;
        if (code == TX_SEND_ACL_DATA)      h4 = H4_ACL;
        else if (code == TX_SEND_SCO_DATA) h4 = H4_SCO;
        else if (code == TX_SEND_ISO_DATA) h4 = H4_ISO;

        (void)send_h4_packet(h4, v.data, v.len);
        free(v.data);
        return write_ok_header(out);
    }

    default:
        return STATUS_UNKNOWN_TRANSACTION;
    }
}

static binder_status_t tf_on_transact(AIBinder* binder, transaction_code_t code,
                                      const AParcel* in, AParcel* out) {
    (void)binder;
    (void)in;

    if (code == TX_GET_INTERFACE_VERSION) {
        binder_status_t st = write_ok_header(out);
        if (st != STATUS_OK) return st;
        return AParcel_writeInt32(out, kTfIfaceVer);
    }
    if (code == TX_GET_INTERFACE_HASH) {
        binder_status_t st = write_ok_header(out);
        if (st != STATUS_OK) return st;
        return AParcel_writeString(out, kTfIfaceHash, (int32_t)strlen(kTfIfaceHash));
    }

    switch (code) {
    /* getModeCurValue/Default/Max/Min, modeReset, setModeLongValue, setModeValue, register/unregisterCallback */
    case FIRST_CALL_TRANSACTION + 0:
    case FIRST_CALL_TRANSACTION + 1:
    case FIRST_CALL_TRANSACTION + 2:
    case FIRST_CALL_TRANSACTION + 3:
    case FIRST_CALL_TRANSACTION + 6:
    case FIRST_CALL_TRANSACTION + 7:
    case FIRST_CALL_TRANSACTION + 8:
    case FIRST_CALL_TRANSACTION + 11:
    case FIRST_CALL_TRANSACTION + 12: {
        binder_status_t st = write_ok_header(out);
        if (st != STATUS_OK) return st;
        return AParcel_writeInt32(out, 0);
    }
    /* getModeValue -> int32[] */
    case FIRST_CALL_TRANSACTION + 4: {
        binder_status_t st = write_ok_header(out);
        if (st != STATUS_OK) return st;
        return AParcel_writeInt32Array(out, NULL, 0);
    }
    /* getTouchEvent, getModeCurValueString, getModeWhiteList, setModePackageName -> String */
    case FIRST_CALL_TRANSACTION + 5:
    case FIRST_CALL_TRANSACTION + 9:
    case FIRST_CALL_TRANSACTION + 10:
    case FIRST_CALL_TRANSACTION + 13: {
        binder_status_t st = write_ok_header(out);
        if (st != STATUS_OK) return st;
        return AParcel_writeString(out, "", 0);
    }
    default:
        return STATUS_UNKNOWN_TRANSACTION;
    }
}

int main(void) {
    ALOGI("starting elish618 AIDL IBluetoothHci V1 mainline HCI_CHANNEL_USER service");
    ABinderProcess_setThreadPoolMaxThreadCount(4);
    ABinderProcess_startThreadPool();

    g_hci_class = AIBinder_Class_define(kHciDescriptor, noop_on_create, noop_on_destroy, hci_on_transact);
    g_cb_class  = AIBinder_Class_define(kCbDescriptor,  noop_on_create, noop_on_destroy, noop_on_transact);
    g_tf_class  = AIBinder_Class_define(kTfDescriptor,  noop_on_create, noop_on_destroy, tf_on_transact);
    g_death_recipient = AIBinder_DeathRecipient_new(on_client_died);
    if (!g_hci_class || !g_cb_class || !g_tf_class || !g_death_recipient) {
        ALOGE("failed to initialize Binder classes");
        return 1;
    }

    AIBinder* binder = AIBinder_new(g_hci_class, (void*)0x1);
    AIBinder_markVintfStability(binder);

    binder_status_t st = AServiceManager_addService(binder, kHciInstance);
    if (st != STATUS_OK) {
        ALOGE("AServiceManager_addService(%s) failed: %d", kHciInstance, st);
        return 1;
    }

    AIBinder* tf_binder = AIBinder_new(g_tf_class, (void*)0x1);
    AIBinder_markVintfStability(tf_binder);
    binder_status_t tf_st = AServiceManager_addService(tf_binder, kTfInstance);
    if (tf_st != STATUS_OK) {
        ALOGW("AServiceManager_addService(%s) failed: %d", kTfInstance, tf_st);
    } else {
        ALOGI("registered %s compatibility stub", kTfInstance);
    }

    ALOGI("registered %s successfully", kHciInstance);
    ABinderProcess_joinThreadPool();
    return 0;
}
