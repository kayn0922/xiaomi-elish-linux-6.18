#ifndef ELISH618_GRALLOC_H
#define ELISH618_GRALLOC_H

#include <stdint.h>
#include <stddef.h>

/*
 * Linux 6.18.32 主线图形栈共享 buffer handle 布局：
 * - numFds = 1: data[0] 为 /dev/dma_heap/system 分配的 dma-buf fd
 * - elish 版 Turnip 直接读取 data[] 的 FourCC、各平面行距和偏移
 * - 兼容 AIMapper V5 (mapper.elish618.so) 与 AIDL IAllocator V2 (elish618_allocator)
 */

#define ELISH618_HANDLE_MAGIC   0x676d736dU /* 'gmsm' */
#define ELISH618_HANDLE_VERSION 1
#define ELISH618_NUM_FDS        1
#define ELISH618_NUM_INTS       24

typedef struct elish618_native_handle {
    int version; /* sizeof(native_handle_t) = 12 */
    int numFds;  /* 1 */
    int numInts; /* ELISH618_NUM_INTS */
    int data[ELISH618_NUM_FDS + ELISH618_NUM_INTS];
} elish618_native_handle_t;

/* data[] 整数槽索引（位于 1 个 fd 之后） */
enum {
    EH_FD           = 0,
    EH_MAGIC        = 1,
    EH_VER          = 2,
    EH_WIDTH        = 3,
    EH_HEIGHT       = 4,
    EH_LAYERS       = 5,
    EH_STRIDE_PX    = 6,  /* 像素步长（供 Android stride / AllocationResult 使用） */
    EH_STRIDE_BYTES = 7,  /* 首平面行字节步长（对齐到 256 字节，满足 Adreno/DPU 对齐） */
    EH_FORMAT       = 8,  /* Android PixelFormat */
    EH_FOURCC       = 9,  /* DRM FourCC */
    EH_MOD_LO       = 10, /* DRM format modifier 低 32 位（0 = LINEAR） */
    EH_MOD_HI       = 11, /* DRM format modifier 高 32 位 */
    EH_USAGE_LO     = 12,
    EH_USAGE_HI     = 13,
    EH_SIZE_LO      = 14, /* 总分配字节数（页对齐） */
    EH_SIZE_HI      = 15,
    EH_ID_LO        = 16, /* 全局唯一 buffer_id */
    EH_ID_HI        = 17,
    EH_DATASPACE    = 18,
    EH_BLEND_MODE   = 19,
    EH_BPP          = 20, /* 首平面每像素字节数 */
    EH_UV_OFFSET    = 21, /* YUV 平面 1 偏移（字节） */
    EH_UV_STRIDE    = 22, /* YUV 平面 1 行步长（字节） */
    EH_V_OFFSET     = 23, /* YV12 第三平面偏移（字节） */
    EH_RESERVED     = 24
};

/* Android PixelFormat 常用值 */
#define HAL_PF_RGBA_8888              1
#define HAL_PF_RGBX_8888              2
#define HAL_PF_RGB_888                3
#define HAL_PF_RGB_565                4
#define HAL_PF_BGRA_8888              5
#define HAL_PF_YCRCB_420_SP           17
#define HAL_PF_RGBA_FP16              22
#define HAL_PF_BLOB                   33
#define HAL_PF_IMPLEMENTATION_DEFINED 34
#define HAL_PF_YCBCR_420_888          35
#define HAL_PF_RGBA_1010102           43
#define HAL_PF_Y8                     0x20203859
#define HAL_PF_Y16                    0x20363159
#define HAL_PF_YV12                   0x32315659

/* DRM FourCC 宏（无外部头依赖） */
#define E6_FOURCC(a,b,c,d) \
    ((uint32_t)(a) | ((uint32_t)(b) << 8) | ((uint32_t)(c) << 16) | ((uint32_t)(d) << 24))

#define E6_DRM_FORMAT_ABGR8888      E6_FOURCC('A','B','2','4')
#define E6_DRM_FORMAT_XBGR8888      E6_FOURCC('X','B','2','4')
#define E6_DRM_FORMAT_ARGB8888      E6_FOURCC('A','R','2','4')
#define E6_DRM_FORMAT_BGR888        E6_FOURCC('B','G','2','4')
#define E6_DRM_FORMAT_RGB565        E6_FOURCC('R','G','1','6')
#define E6_DRM_FORMAT_ABGR2101010   E6_FOURCC('A','B','3','0')
#define E6_DRM_FORMAT_ABGR16161616F E6_FOURCC('A','B','4','H')
#define E6_DRM_FORMAT_NV12          E6_FOURCC('N','V','1','2')
#define E6_DRM_FORMAT_NV21          E6_FOURCC('N','V','2','1')
#define E6_DRM_FORMAT_YVU420        E6_FOURCC('Y','V','1','2')
#define E6_DRM_FORMAT_R8            E6_FOURCC('R','8',' ',' ')

static inline uint32_t e6_align_up(uint32_t val, uint32_t align) {
    return (val + align - 1U) & ~(align - 1U);
}

static inline uint64_t e6_u64_from_pair(int lo, int hi) {
    return ((uint64_t)(uint32_t)hi << 32) | (uint64_t)(uint32_t)lo;
}

/*
 * 计算各格式的对齐步长与总大小：
 * - RGB 系列按 64 像素对齐且行字节对齐到 256 字节，保证 Adreno 650 纹理与 DPU 扫描输出对齐
 * - YUV 4:2:0 按偶数高度分配，Turnip 要求每个线性平面的行距都是 64 字节的倍数
 */
typedef struct elish618_layout {
    int32_t  resolved_format;
    uint32_t fourcc;
    uint32_t bpp;
    uint32_t stride_px;
    uint32_t stride_bytes;
    uint32_t uv_offset;
    uint32_t uv_stride;
    uint32_t v_offset;
    uint64_t total_size;
} elish618_layout_t;

static inline int elish618_calc_layout(uint32_t width, uint32_t height,
                                       uint32_t layers, int32_t format,
                                       uint64_t usage, elish618_layout_t *out) {
    if (width == 0 || height == 0) return -1;
    if (layers == 0) layers = 1;

    int32_t fmt = format;
    if (fmt == HAL_PF_IMPLEMENTATION_DEFINED) {
        /* 相机直写或纯视频编码流走 NV12；带 GPU 渲染 (HW_RENDER，如屏幕录制 VirtualDisplay) 走 RGBA_8888 */
        if ((usage & (1ULL << 17)) || ((usage & (1ULL << 16)) && !(usage & (1ULL << 9)))) {
            fmt = HAL_PF_YCBCR_420_888;
        } else {
            fmt = HAL_PF_RGBA_8888;
        }
    }

    out->resolved_format = fmt;
    out->uv_offset = 0;
    out->uv_stride = 0;
    out->v_offset  = 0;

    switch (fmt) {
    case HAL_PF_RGBA_8888:
        out->fourcc = E6_DRM_FORMAT_ABGR8888;
        out->bpp = 4;
        break;
    case HAL_PF_RGBX_8888:
        out->fourcc = E6_DRM_FORMAT_XBGR8888;
        out->bpp = 4;
        break;
    case HAL_PF_BGRA_8888:
        out->fourcc = E6_DRM_FORMAT_ARGB8888;
        out->bpp = 4;
        break;
    case HAL_PF_RGBA_1010102:
        out->fourcc = E6_DRM_FORMAT_ABGR2101010;
        out->bpp = 4;
        break;
    case HAL_PF_RGBA_FP16:
        out->fourcc = E6_DRM_FORMAT_ABGR16161616F;
        out->bpp = 8;
        break;
    case HAL_PF_RGB_888:
        out->fourcc = E6_DRM_FORMAT_BGR888;
        out->bpp = 3;
        break;
    case HAL_PF_RGB_565:
        out->fourcc = E6_DRM_FORMAT_RGB565;
        out->bpp = 2;
        break;
    case HAL_PF_BLOB:
        out->fourcc = 0;
        out->bpp = 1;
        out->stride_px = width;
        out->stride_bytes = width;
        out->total_size = e6_align_up((uint64_t)width * height * layers, 4096);
        return 0;
    case HAL_PF_Y8:
        out->fourcc = E6_DRM_FORMAT_R8;
        out->bpp = 1;
        break;
    case HAL_PF_YCBCR_420_888:
    case HAL_PF_YCRCB_420_SP: {
        uint32_t ah = e6_align_up(height, 2);
        out->fourcc = (fmt == HAL_PF_YCRCB_420_SP) ? E6_DRM_FORMAT_NV21 : E6_DRM_FORMAT_NV12;
        out->bpp = 1;
        out->stride_px = e6_align_up(width, 64);
        out->stride_bytes = out->stride_px;
        out->uv_stride = out->stride_bytes;
        out->uv_offset = out->stride_bytes * ah;
        uint64_t plane_total = (uint64_t)out->uv_offset + (uint64_t)out->uv_stride * (ah / 2);
        out->total_size = (plane_total * layers + 4095ULL) & ~4095ULL;
        return 0;
    }
    case HAL_PF_YV12: {
        uint32_t ah = e6_align_up(height, 2);
        out->fourcc = E6_DRM_FORMAT_YVU420;
        out->bpp = 1;
        /* Android YV12 的色度行距由亮度行距减半得到，不能单独给色度平面补齐。 */
        out->stride_px = e6_align_up(width, 128);
        out->stride_bytes = out->stride_px;
        out->uv_stride = out->stride_bytes / 2;
        out->uv_offset = out->stride_bytes * ah;
        out->v_offset  = out->uv_offset + out->uv_stride * (ah / 2);
        uint64_t plane_total = (uint64_t)out->v_offset + (uint64_t)out->uv_stride * (ah / 2);
        out->total_size = (plane_total * layers + 4095ULL) & ~4095ULL;
        return 0;
    }
    default:
        return -1;
    }

    /* 线性 RGB：步长按 64 像素对齐，保证 4bpp=256B 对齐、2bpp=128B 对齐 */
    out->stride_px = e6_align_up(width, 64);
    out->stride_bytes = out->stride_px * out->bpp;
    uint32_t ah = e6_align_up(height, 4);
    uint64_t raw = (uint64_t)out->stride_bytes * ah * layers;
    out->total_size = (raw + 4095ULL) & ~4095ULL;
    return 0;
}

#endif /* ELISH618_GRALLOC_H */
