#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <linux/dma-heap.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/system_properties.h>
#include <unistd.h>

#include <android/binder_ibinder.h>
#include <android/binder_parcel.h>
#include <android/binder_status.h>
#include <android/hardware_buffer.h>
#include <android/log.h>

#include "elish618_gralloc.h"

/* LLNDK libbinder_ndk.so 导出的进程与 ServiceManager 符号（不在 NDK 公共头中） */
extern void AIBinder_markVintfStability(AIBinder* binder);
extern bool ABinderProcess_setThreadPoolMaxThreadCount(uint32_t numThreads);
extern void ABinderProcess_startThreadPool(void);
extern void ABinderProcess_joinThreadPool(void);
extern binder_status_t AServiceManager_addService(AIBinder* binder, const char* instance);

#define LOG_TAG "elish618_allocator"
#define ALOGI(...) __android_log_print(ANDROID_LOG_INFO,  LOG_TAG, __VA_ARGS__)
#define ALOGW(...) __android_log_print(ANDROID_LOG_WARN,  LOG_TAG, __VA_ARGS__)
#define ALOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)

static const char* kDescriptor   = "android.hardware.graphics.allocator.IAllocator";
static const char* kInstanceName = "android.hardware.graphics.allocator.IAllocator/default";
static const char* kMapperSuffix = "elish618";
static const char* kIfaceHash    = "9499fec09c544e9de5be3c87125721600f8ade66";
static const int32_t kIfaceVer   = 2;

/* AIDL IAllocator 事务号 */
enum {
    TX_ALLOCATE                  = FIRST_CALL_TRANSACTION + 0,
    TX_ALLOCATE2                 = FIRST_CALL_TRANSACTION + 1,
    TX_IS_SUPPORTED              = FIRST_CALL_TRANSACTION + 2,
    TX_GET_IMAPPER_LIB_SUFFIX    = FIRST_CALL_TRANSACTION + 3,
    TX_GET_INTERFACE_HASH        = FIRST_CALL_TRANSACTION + 16777213,
    TX_GET_INTERFACE_VERSION     = FIRST_CALL_TRANSACTION + 16777214,
};

/* AllocationError 枚举值（来自 android.hardware.graphics.allocator.AllocationError） */
enum {
    ALLOC_ERR_BAD_DESCRIPTOR = 1,
    ALLOC_ERR_NO_RESOURCES   = 5,
    ALLOC_ERR_UNSUPPORTED    = 7,
};

#define BUFFER_USAGE_PROTECTED (1ULL << 14)

static int g_heap_fd = -1;
static atomic_uint_fast64_t g_next_id = 1;

typedef struct desc_info {
    char     name[128];
    int32_t  width;
    int32_t  height;
    int32_t  layer_count;
    int32_t  format;
    uint64_t usage;
    int64_t  reserved_size;
} desc_info_t;

static bool byte_array_alloc(void* arrayData, int32_t length, int8_t** outBuffer) {
    if (length < 0) return false;
    if (length == 0) {
        *outBuffer = NULL;
        return true;
    }
    if (length <= 128) {
        *outBuffer = (int8_t*)arrayData;
        return true;
    }
    /* 防御超长数组，截断由调用方处理 */
    return false;
}

static binder_status_t read_buffer_descriptor_info(const AParcel* in, desc_info_t* d) {
    memset(d, 0, sizeof(*d));
    int32_t non_null = 0;
    binder_status_t st = AParcel_readInt32(in, &non_null);
    if (st != STATUS_OK) return st;
    if (non_null == 0) return STATUS_UNEXPECTED_NULL;

    int32_t start = AParcel_getDataPosition(in);
    int32_t psize = 0;
    st = AParcel_readInt32(in, &psize);
    if (st != STATUS_OK || psize < 4) return STATUS_BAD_VALUE;
    int32_t end_pos = start + psize;

    if (AParcel_getDataPosition(in) < end_pos) {
        st = AParcel_readByteArray(in, d->name, byte_array_alloc);
        if (st != STATUS_OK) return st;
        d->name[127] = '\0';
    }
    if (AParcel_getDataPosition(in) < end_pos) {
        st = AParcel_readInt32(in, &d->width);
        if (st != STATUS_OK) return st;
    }
    if (AParcel_getDataPosition(in) < end_pos) {
        st = AParcel_readInt32(in, &d->height);
        if (st != STATUS_OK) return st;
    }
    if (AParcel_getDataPosition(in) < end_pos) {
        st = AParcel_readInt32(in, &d->layer_count);
        if (st != STATUS_OK) return st;
    }
    if (AParcel_getDataPosition(in) < end_pos) {
        st = AParcel_readInt32(in, &d->format);
        if (st != STATUS_OK) return st;
    }
    if (AParcel_getDataPosition(in) < end_pos) {
        int64_t u = 0;
        st = AParcel_readInt64(in, &u);
        if (st != STATUS_OK) return st;
        d->usage = (uint64_t)u;
    }
    if (AParcel_getDataPosition(in) < end_pos) {
        st = AParcel_readInt64(in, &d->reserved_size);
        if (st != STATUS_OK) return st;
    }
    /* 跳至 parcelable 结尾（兼容 additionalOptions 及未来扩展字段） */
    return AParcel_setDataPosition(in, end_pos);
}

static bool desc_is_supported(const desc_info_t* d, elish618_layout_t* layout_out) {
    if (d->width <= 0 || d->height <= 0 || d->layer_count <= 0) return false;
    if (d->reserved_size > 0) return false;
    if (d->usage & BUFFER_USAGE_PROTECTED) return false;
    elish618_layout_t tmp;
    elish618_layout_t* lo = layout_out ? layout_out : &tmp;
    if (elish618_calc_layout((uint32_t)d->width, (uint32_t)d->height,
                             (uint32_t)d->layer_count, d->format, d->usage, lo) != 0) return false;

    /* K81A 的 Turnip 25.0.3 只支持采样 NV12、YV12，不提供外部 YUV 渲染目标。
     * 分配和 isSupported 必须一致，让调用者在选格式时回退，而非导入 EGL 后才失败。
     * 不移除调用者的写入标志，也不改变相机或 CPU 使用的 NV21 色度顺序。 */
    switch (lo->resolved_format) {
    case HAL_PF_YCRCB_420_SP:
        return !(d->usage & (AHARDWAREBUFFER_USAGE_GPU_FRAMEBUFFER |
                             AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE));
    case HAL_PF_YCBCR_420_888:
    case HAL_PF_YV12:
        return !(d->usage & AHARDWAREBUFFER_USAGE_GPU_FRAMEBUFFER);
    default:
        return true;
    }
}

static int alloc_dmabuf(uint64_t size) {
    if (g_heap_fd < 0) {
        g_heap_fd = open("/dev/dma_heap/system", O_RDONLY | O_CLOEXEC);
        if (g_heap_fd < 0) {
            ALOGE("open /dev/dma_heap/system failed: %s", strerror(errno));
            return -1;
        }
    }
    struct dma_heap_allocation_data req;
    memset(&req, 0, sizeof(req));
    req.len = size;
    req.fd_flags = O_RDWR | O_CLOEXEC;
    req.heap_flags = 0;
    if (ioctl(g_heap_fd, DMA_HEAP_IOCTL_ALLOC, &req) < 0) {
        ALOGE("DMA_HEAP_IOCTL_ALLOC(len=%" PRIu64 ") failed: %s", size, strerror(errno));
        return -1;
    }
    return (int)req.fd;
}

static binder_status_t write_pfd_elem(AParcel* parcel, const void* arrayData, size_t index) {
    const int* fds = (const int*)arrayData;
    return AParcel_writeParcelFileDescriptor(parcel, fds[index]);
}

static binder_status_t write_native_handle_elem(AParcel* parcel, const void* arrayData, size_t index) {
    const elish618_native_handle_t* arr = (const elish618_native_handle_t*)arrayData;
    const elish618_native_handle_t* h = &arr[index];

    binder_status_t st = AParcel_writeInt32(parcel, 1); /* non-null NativeHandle */
    if (st != STATUS_OK) return st;

    int32_t start = AParcel_getDataPosition(parcel);
    st = AParcel_writeInt32(parcel, 0); /* size placeholder */
    if (st != STATUS_OK) return st;

    st = AParcel_writeParcelableArray(parcel, &h->data[0], ELISH618_NUM_FDS, write_pfd_elem);
    if (st != STATUS_OK) return st;

    st = AParcel_writeInt32Array(parcel, &h->data[ELISH618_NUM_FDS], ELISH618_NUM_INTS);
    if (st != STATUS_OK) return st;

    int32_t end = AParcel_getDataPosition(parcel);
    st = AParcel_setDataPosition(parcel, start);
    if (st != STATUS_OK) return st;
    st = AParcel_writeInt32(parcel, end - start);
    if (st != STATUS_OK) return st;
    return AParcel_setDataPosition(parcel, end);
}

static binder_status_t write_service_error(AParcel* out, int32_t err_code, const char* msg) {
    AStatus* st = AStatus_fromServiceSpecificErrorWithMessage(err_code, msg);
    binder_status_t ret = AParcel_writeStatusHeader(out, st);
    AStatus_delete(st);
    return ret;
}

static binder_status_t write_ok_status(AParcel* out) {
    AStatus* st = AStatus_newOk();
    binder_status_t ret = AParcel_writeStatusHeader(out, st);
    AStatus_delete(st);
    return ret;
}

static binder_status_t handle_allocate2(const AParcel* in, AParcel* out) {
    desc_info_t d;
    binder_status_t st = read_buffer_descriptor_info(in, &d);
    if (st != STATUS_OK) return st;

    int32_t count = 0;
    st = AParcel_readInt32(in, &count);
    if (st != STATUS_OK) return st;
    if (count < 0 || count > 64) {
        return write_service_error(out, ALLOC_ERR_BAD_DESCRIPTOR, "invalid count");
    }

    elish618_layout_t lo;
    if (!desc_is_supported(&d, &lo)) {
        ALOGW("allocate2 unsupported: %dx%d fmt=%d usage=0x%" PRIx64 " res=%" PRId64 " (%s)",
              d.width, d.height, d.format, d.usage, d.reserved_size, d.name);
        return write_service_error(out, ALLOC_ERR_UNSUPPORTED, "unsupported descriptor");
    }

    elish618_native_handle_t* handles = NULL;
    if (count > 0) {
        handles = calloc((size_t)count, sizeof(*handles));
        if (!handles) {
            return write_service_error(out, ALLOC_ERR_NO_RESOURCES, "oom");
        }
    }

    int allocated = 0;
    for (int i = 0; i < count; i++) {
        int fd = alloc_dmabuf(lo.total_size);
        if (fd < 0) {
            for (int j = 0; j < allocated; j++) close(handles[j].data[EH_FD]);
            free(handles);
            return write_service_error(out, ALLOC_ERR_NO_RESOURCES, "dma_heap alloc failed");
        }
        uint64_t bid = atomic_fetch_add(&g_next_id, 1);
        elish618_native_handle_t* h = &handles[i];
        h->version = 12;
        h->numFds  = ELISH618_NUM_FDS;
        h->numInts = ELISH618_NUM_INTS;
        h->data[EH_FD]           = fd;
        h->data[EH_MAGIC]        = (int)ELISH618_HANDLE_MAGIC;
        h->data[EH_VER]          = ELISH618_HANDLE_VERSION;
        h->data[EH_WIDTH]        = d.width;
        h->data[EH_HEIGHT]       = d.height;
        h->data[EH_LAYERS]       = d.layer_count;
        h->data[EH_STRIDE_PX]    = (int)lo.stride_px;
        h->data[EH_STRIDE_BYTES] = (int)lo.stride_bytes;
        h->data[EH_FORMAT]       = lo.resolved_format;
        h->data[EH_FOURCC]       = (int)lo.fourcc;
        h->data[EH_MOD_LO]       = 0;
        h->data[EH_MOD_HI]       = 0;
        h->data[EH_USAGE_LO]     = (int)(uint32_t)(d.usage & 0xffffffffULL);
        h->data[EH_USAGE_HI]     = (int)(uint32_t)(d.usage >> 32);
        h->data[EH_SIZE_LO]      = (int)(uint32_t)(lo.total_size & 0xffffffffULL);
        h->data[EH_SIZE_HI]      = (int)(uint32_t)(lo.total_size >> 32);
        h->data[EH_ID_LO]        = (int)(uint32_t)(bid & 0xffffffffULL);
        h->data[EH_ID_HI]        = (int)(uint32_t)(bid >> 32);
        h->data[EH_DATASPACE]    = 0;
        h->data[EH_BLEND_MODE]   = 0;
        h->data[EH_BPP]          = (int)lo.bpp;
        h->data[EH_UV_OFFSET]    = (int)lo.uv_offset;
        h->data[EH_UV_STRIDE]    = (int)lo.uv_stride;
        h->data[EH_V_OFFSET]     = (int)lo.v_offset;
        h->data[EH_RESERVED]     = 0;
        allocated++;
    }

    st = write_ok_status(out);
    if (st == STATUS_OK) st = AParcel_writeInt32(out, 1); /* non-null AllocationResult */
    int32_t res_start = AParcel_getDataPosition(out);
    if (st == STATUS_OK) st = AParcel_writeInt32(out, 0); /* size placeholder */
    if (st == STATUS_OK) st = AParcel_writeInt32(out, (int32_t)lo.stride_px);
    if (st == STATUS_OK) {
        st = AParcel_writeParcelableArray(out, handles, count, write_native_handle_elem);
    }
    if (st == STATUS_OK) {
        int32_t res_end = AParcel_getDataPosition(out);
        st = AParcel_setDataPosition(out, res_start);
        if (st == STATUS_OK) st = AParcel_writeInt32(out, res_end - res_start);
        if (st == STATUS_OK) st = AParcel_setDataPosition(out, res_end);
    }

    /* Parcel 内部已 dup fd，此处释放服务端句柄避免 fd 泄漏 */
    for (int i = 0; i < allocated; i++) {
        close(handles[i].data[EH_FD]);
    }
    free(handles);
    return st;
}

static binder_status_t on_transact(AIBinder* binder, transaction_code_t code,
                                   const AParcel* in, AParcel* out) {
    (void)binder;
    switch (code) {
    case TX_ALLOCATE:
        return write_service_error(out, ALLOC_ERR_UNSUPPORTED, "use allocate2");
    case TX_ALLOCATE2:
        return handle_allocate2(in, out);
    case TX_IS_SUPPORTED: {
        desc_info_t d;
        binder_status_t st = read_buffer_descriptor_info(in, &d);
        if (st != STATUS_OK) return st;
        bool ok = desc_is_supported(&d, NULL);
        st = write_ok_status(out);
        if (st != STATUS_OK) return st;
        return AParcel_writeBool(out, ok);
    }
    case TX_GET_IMAPPER_LIB_SUFFIX: {
        binder_status_t st = write_ok_status(out);
        if (st != STATUS_OK) return st;
        return AParcel_writeString(out, kMapperSuffix, (int32_t)strlen(kMapperSuffix));
    }
    case TX_GET_INTERFACE_VERSION: {
        binder_status_t st = write_ok_status(out);
        if (st != STATUS_OK) return st;
        return AParcel_writeInt32(out, kIfaceVer);
    }
    case TX_GET_INTERFACE_HASH: {
        binder_status_t st = write_ok_status(out);
        if (st != STATUS_OK) return st;
        return AParcel_writeString(out, kIfaceHash, (int32_t)strlen(kIfaceHash));
    }
    default:
        return STATUS_UNKNOWN_TRANSACTION;
    }
}

static void* on_create(void* args) { return args; }
static void on_destroy(void* userData) { (void)userData; }

int main(void) {
    ALOGI("starting elish618 AIDL IAllocator V2 service");

    g_heap_fd = open("/dev/dma_heap/system", O_RDONLY | O_CLOEXEC);
    if (g_heap_fd < 0) {
        ALOGE("initial open /dev/dma_heap/system failed: %s (will retry)", strerror(errno));
    }

    for (int w = 0; w < 150; w++) {
        char sm_st[PROP_VALUE_MAX] = {0};
        __system_property_get("init.svc.servicemanager", sm_st);
        if (access("/dev/binderfs/binder", R_OK | W_OK) == 0 && strcmp(sm_st, "running") == 0) {
            break;
        }
        usleep(100000);
    }

    ABinderProcess_setThreadPoolMaxThreadCount(4);
    ABinderProcess_startThreadPool();

    AIBinder_Class* clazz = AIBinder_Class_define(kDescriptor, on_create, on_destroy, on_transact);
    if (!clazz) {
        ALOGE("AIBinder_Class_define failed");
        return 1;
    }

    AIBinder* binder = AIBinder_new(clazz, NULL);
    if (!binder) {
        ALOGE("AIBinder_new failed");
        return 1;
    }
    AIBinder_markVintfStability(binder);

    binder_status_t st = STATUS_FAILED_TRANSACTION;
    for (int retry = 0; retry < 100; retry++) {
        st = AServiceManager_addService(binder, kInstanceName);
        if (st == STATUS_OK) break;
        usleep(100000);
    }
    ALOGI("AServiceManager_addService(%s) = %d", kInstanceName, (int)st);
    if (st != STATUS_OK) {
        AIBinder_decStrong(binder);
        return 2;
    }

    ABinderProcess_joinThreadPool();
    AIBinder_decStrong(binder);
    return 0;
}
