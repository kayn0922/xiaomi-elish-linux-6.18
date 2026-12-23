/*
 * audio_hal_internal.h — 小米平板 5 Pro (elish) Linux 6.18.32 Audio Primary HAL 内部结构与原型定义
 */

#ifndef ELISH618_AUDIO_HAL_INTERNAL_H_
#define ELISH618_AUDIO_HAL_INTERNAL_H_

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include <android/log.h>
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <limits.h>
#include <math.h>
#include <poll.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sound/asound.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#define LOG_TAG "elish618_audio"
#define ALOGI(...) __android_log_print(ANDROID_LOG_INFO,  LOG_TAG, __VA_ARGS__)
#define ALOGW(...) __android_log_print(ANDROID_LOG_WARN,  LOG_TAG, __VA_ARGS__)
#define ALOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)

#define ELISH_AUDIO_INTERNAL __attribute__((visibility("hidden")))

/* ============================================================================
 * 1. Android libhardware / audio.h 标准 ABI 定义 (严格对齐 32/64 位偏移)
 * ============================================================================ */

#define MAKE_TAG_CONSTANT(A, B, C, D) (((A) << 24) | ((B) << 16) | ((C) << 8) | (D))
#define HARDWARE_MODULE_TAG MAKE_TAG_CONSTANT('H', 'W', 'M', 'T')
#define HARDWARE_DEVICE_TAG MAKE_TAG_CONSTANT('H', 'W', 'D', 'T')

#define HARDWARE_MAKE_API_VERSION(maj, min) ((((maj) & 0xff) << 8) | ((min) & 0xff))
#define HARDWARE_HAL_API_VERSION      HARDWARE_MAKE_API_VERSION(1, 0)
#define AUDIO_MODULE_API_VERSION_0_1  HARDWARE_MAKE_API_VERSION(0, 1)
#define AUDIO_DEVICE_API_VERSION_2_0  HARDWARE_MAKE_API_VERSION(2, 0)

#define AUDIO_HARDWARE_MODULE_ID      "audio"
#define AUDIO_HARDWARE_INTERFACE      "audio_hw_if"

typedef int audio_io_handle_t;
typedef uint32_t audio_devices_t;
typedef uint32_t audio_channel_mask_t;
typedef uint32_t audio_output_flags_t;
typedef uint32_t audio_input_flags_t;
typedef int audio_mode_t;
typedef int audio_source_t;

typedef enum {
    AUDIO_FORMAT_DEFAULT             = 0,
    AUDIO_FORMAT_PCM_16_BIT          = 0x1u,
    AUDIO_FORMAT_PCM_8_BIT           = 0x2u,
    AUDIO_FORMAT_PCM_32_BIT          = 0x3u,
    AUDIO_FORMAT_PCM_8_24_BIT        = 0x4u,
    AUDIO_FORMAT_PCM_FLOAT           = 0x5u,
    AUDIO_FORMAT_PCM_24_BIT_PACKED   = 0x6u,
} audio_format_t;

#define AUDIO_CHANNEL_OUT_MONO        0x1u
#define AUDIO_CHANNEL_OUT_STEREO      0x3u
#define AUDIO_CHANNEL_IN_MONO         0x10u
#define AUDIO_CHANNEL_IN_STEREO       0x0cu

#define AUDIO_DEVICE_IN_WIRED_HEADSET 0x80000010u
#define AUDIO_DEVICE_IN_BACK_MIC      0x80000080u
#define AUDIO_SOURCE_VOICE_COMMUNICATION 7
#define AUDIO_MODE_IN_CALL 2
#define AUDIO_MODE_IN_COMMUNICATION 3

#define AUDIO_DEVICE_OUT_WIRED_HEADSET    0x4u
#define AUDIO_DEVICE_OUT_WIRED_HEADPHONE  0x8u
#define AUDIO_DEVICE_OUT_LINE             0x20000u
#define AUDIO_DEVICE_OUT_WIRED_MASK       (AUDIO_DEVICE_OUT_WIRED_HEADSET | \
                                           AUDIO_DEVICE_OUT_WIRED_HEADPHONE | \
                                           AUDIO_DEVICE_OUT_LINE)
#define AUDIO_DEVICE_OUT_BLUETOOTH_A2DP             0x80u
#define AUDIO_DEVICE_OUT_BLUETOOTH_A2DP_HEADPHONES  0x100u
#define AUDIO_DEVICE_OUT_BLUETOOTH_A2DP_SPEAKER     0x200u
#define AUDIO_DEVICE_OUT_BLUETOOTH_A2DP_MASK        (AUDIO_DEVICE_OUT_BLUETOOTH_A2DP | \
                                                    AUDIO_DEVICE_OUT_BLUETOOTH_A2DP_HEADPHONES | \
                                                    AUDIO_DEVICE_OUT_BLUETOOTH_A2DP_SPEAKER)

struct hw_module_t;
struct hw_device_t;

typedef struct hw_module_methods_t {
    int (*open)(const struct hw_module_t *module, const char *id, struct hw_device_t **device);
} hw_module_methods_t;

typedef struct hw_module_t {
    uint32_t tag;
    uint16_t module_api_version;
    uint16_t hal_api_version;
    const char *id;
    const char *name;
    const char *author;
    hw_module_methods_t *methods;
    void *dso;
#ifdef __LP64__
    uint64_t reserved[32 - 7];
#else
    uint32_t reserved[32 - 7];
#endif
} hw_module_t;

typedef struct hw_device_t {
    uint32_t tag;
    uint32_t version;
    struct hw_module_t *module;
    uintptr_t reserved[12];
    int (*close)(struct hw_device_t *device);
} hw_device_t;

typedef struct audio_config {
    uint32_t sample_rate;
    audio_channel_mask_t channel_mask;
    audio_format_t format;
    void *offload_info_unused;
    size_t frame_count;
} audio_config_t;

struct audio_stream;
struct audio_stream_out;
struct audio_stream_in;
struct audio_hw_device;

typedef struct audio_stream {
    uint32_t (*get_sample_rate)(const struct audio_stream *stream);
    int (*set_sample_rate)(struct audio_stream *stream, uint32_t rate);
    size_t (*get_buffer_size)(const struct audio_stream *stream);
    audio_channel_mask_t (*get_channels)(const struct audio_stream *stream);
    audio_format_t (*get_format)(const struct audio_stream *stream);
    int (*set_format)(struct audio_stream *stream, audio_format_t format);
    int (*standby)(struct audio_stream *stream);
    int (*dump)(const struct audio_stream *stream, int fd);
    audio_devices_t (*get_device)(const struct audio_stream *stream);
    int (*set_device)(struct audio_stream *stream, audio_devices_t device);
    int (*set_parameters)(struct audio_stream *stream, const char *kv_pairs);
    char *(*get_parameters)(const struct audio_stream *stream, const char *keys);
    int (*add_audio_effect)(const struct audio_stream *stream, void *effect);
    int (*remove_audio_effect)(const struct audio_stream *stream, void *effect);
} audio_stream_t;

typedef struct audio_stream_out {
    audio_stream_t common;
    uint32_t (*get_latency)(const struct audio_stream_out *stream);
    int (*set_volume)(struct audio_stream_out *stream, float left, float right);
    ssize_t (*write)(struct audio_stream_out *stream, const void *buffer, size_t bytes);
    int (*get_render_position)(const struct audio_stream_out *stream, uint32_t *dsp_frames);
    int (*get_next_write_timestamp)(const struct audio_stream_out *stream, int64_t *timestamp);
    int (*set_callback)(struct audio_stream_out *stream, void *callback, void *cookie);
    int (*pause)(struct audio_stream_out *stream);
    int (*resume)(struct audio_stream_out *stream);
    int (*drain)(struct audio_stream_out *stream, int type);
    int (*flush)(struct audio_stream_out *stream);
    int (*get_presentation_position)(const struct audio_stream_out *stream,
                                     uint64_t *frames, struct timespec *timestamp);
    int (*start)(const struct audio_stream_out *stream);
    int (*stop)(const struct audio_stream_out *stream);
    int (*create_mmap_buffer)(const struct audio_stream_out *stream, int32_t min_size_frames, void *info);
    int (*get_mmap_position)(const struct audio_stream_out *stream, void *position);
    int (*update_source_metadata)(struct audio_stream_out *stream, const void *source_metadata);
    void *reserved_ext[8];
} audio_stream_out_t;

typedef struct audio_stream_in {
    audio_stream_t common;
    int (*set_gain)(struct audio_stream_in *stream, float gain);
    ssize_t (*read)(struct audio_stream_in *stream, void *buffer, size_t bytes);
    uint32_t (*get_input_frames_lost)(struct audio_stream_in *stream);
    int (*get_capture_position)(const struct audio_stream_in *stream, int64_t *frames, int64_t *time);
    int (*start)(const struct audio_stream_in *stream);
    int (*stop)(const struct audio_stream_in *stream);
    int (*create_mmap_buffer)(const struct audio_stream_in *stream, int32_t min_size_frames, void *info);
    int (*get_mmap_position)(const struct audio_stream_in *stream, void *position);
    int (*get_active_microphones)(const struct audio_stream_in *stream, void *mic_array, size_t *mic_count);
    int (*set_microphone_direction)(const struct audio_stream_in *stream, int direction);
    int (*set_microphone_field_dimension)(const struct audio_stream_in *stream, float zoom);
    void (*update_sink_metadata)(struct audio_stream_in *stream, const void *sink_metadata);
    void *reserved_ext[8];
} audio_stream_in_t;

typedef struct audio_hw_device {
    hw_device_t common;
    uint32_t (*get_supported_devices)(const struct audio_hw_device *dev);
    int (*init_check)(const struct audio_hw_device *dev);
    int (*set_voice_volume)(struct audio_hw_device *dev, float volume);
    int (*set_master_volume)(struct audio_hw_device *dev, float volume);
    int (*get_master_volume)(struct audio_hw_device *dev, float *volume);
    int (*set_mode)(struct audio_hw_device *dev, audio_mode_t mode);
    int (*set_mic_mute)(struct audio_hw_device *dev, bool state);
    int (*get_mic_mute)(const struct audio_hw_device *dev, bool *state);
    int (*set_parameters)(struct audio_hw_device *dev, const char *kv_pairs);
    char *(*get_parameters)(const struct audio_hw_device *dev, const char *keys);
    size_t (*get_input_buffer_size)(const struct audio_hw_device *dev, const audio_config_t *config);
    int (*open_output_stream)(struct audio_hw_device *dev, audio_io_handle_t handle,
                              audio_devices_t devices, audio_output_flags_t flags,
                              audio_config_t *config, audio_stream_out_t **stream_out,
                              const char *address);
    void (*close_output_stream)(struct audio_hw_device *dev, audio_stream_out_t *stream_out);
    int (*open_input_stream)(struct audio_hw_device *dev, audio_io_handle_t handle,
                             audio_devices_t devices, audio_config_t *config,
                             audio_stream_in_t **stream_in, audio_input_flags_t flags,
                             const char *address, audio_source_t source);
    void (*close_input_stream)(struct audio_hw_device *dev, audio_stream_in_t *stream_in);
    int (*dump)(const struct audio_hw_device *dev, int fd);
    int (*set_master_mute)(struct audio_hw_device *dev, bool mute);
    int (*get_master_mute)(struct audio_hw_device *dev, bool *mute);
    int (*create_audio_patch)(struct audio_hw_device *dev, unsigned int num_sources,
                              const void *sources, unsigned int num_sinks,
                              const void *sinks, int *handle);
    int (*release_audio_patch)(struct audio_hw_device *dev, int handle);
    int (*get_audio_port)(struct audio_hw_device *dev, void *port);
    int (*set_audio_port_config)(struct audio_hw_device *dev, const void *config);
    int (*get_microphones)(const struct audio_hw_device *dev, void *mic_array, size_t *mic_count);
} audio_hw_device_t;

typedef struct audio_module {
    hw_module_t common;
} audio_module_t;

/* ============================================================================
 * 2. 硬件常量与设备/流状态结构
 * ============================================================================ */

#define HW_RATE            48000U
#define HW_CHANNELS        2U
#define HW_PERIOD_FRAMES   960U   /* 20ms @ 48kHz */
#define HW_PERIOD_COUNT    8U
#define HW_BUFFER_FRAMES   (HW_PERIOD_FRAMES * HW_PERIOD_COUNT)

/* 仅用于现有 ASP 通路，不能套用厂商 DSP 保护模式的增益。 */
#define SAFE_CS35L41_ANALOG_GAIN 12

typedef struct elish_audio_device {
    audio_hw_device_t hw;
    pthread_mutex_t lock;
    pthread_mutex_t out_pcm_lock;
    int shared_out_fd;
    bool headphone;
    int active_out_streams;
    float master_vol;
    float voice_vol;
    bool master_mute;
    bool mic_mute;
    audio_mode_t mode;
} elish_audio_device_t;

typedef struct elish_stream_out {
    audio_stream_out_t stream;
    elish_audio_device_t *dev;
    pthread_mutex_t lock;
    uint32_t sample_rate;
    audio_channel_mask_t channel_mask;
    audio_format_t format;
    audio_devices_t devices;
    float vol_l;
    float vol_r;
    int pcm_fd;
    bool standby;
    uint64_t rendered_frames;
    uint64_t session_start_frames;
    int16_t conv_buf[HW_BUFFER_FRAMES * HW_CHANNELS];
} elish_stream_out_t;

typedef struct elish_stream_in {
    audio_stream_in_t stream;
    elish_audio_device_t *dev;
    pthread_mutex_t lock;
    uint32_t sample_rate;
    audio_channel_mask_t channel_mask;
    audio_format_t format;
    audio_devices_t devices;
    int pcm_fd;
    bool standby;
    audio_source_t source;
    uint64_t captured_frames;
    int16_t hw_buf[HW_BUFFER_FRAMES * HW_CHANNELS];
} elish_stream_in_t;

static inline size_t bytes_per_sample(audio_format_t fmt) {
    switch (fmt) {
    case AUDIO_FORMAT_PCM_8_BIT:         return 1;
    case AUDIO_FORMAT_PCM_16_BIT:        return 2;
    case AUDIO_FORMAT_PCM_24_BIT_PACKED: return 3;
    case AUDIO_FORMAT_PCM_32_BIT:
    case AUDIO_FORMAT_PCM_8_24_BIT:
    case AUDIO_FORMAT_PCM_FLOAT:         return 4;
    default:                             return 2;
    }
}

static inline uint32_t popcount32(uint32_t x) {
    return (uint32_t)__builtin_popcount(x);
}

static inline size_t out_frame_size(const elish_stream_out_t *out) {
    uint32_t ch = popcount32(out->channel_mask & 0x3fffffffU);
    if (ch == 0) ch = 2;
    return (size_t)ch * bytes_per_sample(out->format);
}

static inline size_t in_frame_size(const elish_stream_in_t *in) {
    uint32_t ch = (in->channel_mask == AUDIO_CHANNEL_IN_MONO) ? 1U : 2U;
    return (size_t)ch * bytes_per_sample(in->format);
}

/* ============================================================================
 * 3. 模块内部跨文件函数原型 (hidden visibility)
 * ============================================================================ */

/* alsa_mixer_pcm.c */
ELISH_AUDIO_INTERNAL int configure_capture_route(const elish_stream_in_t *in);
ELISH_AUDIO_INTERNAL int configure_playback_route(bool use_headphone, audio_mode_t mode);
ELISH_AUDIO_INTERNAL int open_alsa_pcm(const char *devnode, bool is_capture);

/* audio_streams.c */
ELISH_AUDIO_INTERNAL int apply_output_route_locked(elish_audio_device_t *adev, bool headphone);
ELISH_AUDIO_INTERNAL uint32_t out_get_sample_rate(const audio_stream_t *s);
ELISH_AUDIO_INTERNAL int out_set_sample_rate(audio_stream_t *s, uint32_t rate);
ELISH_AUDIO_INTERNAL size_t out_get_buffer_size(const audio_stream_t *s);
ELISH_AUDIO_INTERNAL audio_channel_mask_t out_get_channels(const audio_stream_t *s);
ELISH_AUDIO_INTERNAL audio_format_t out_get_format(const audio_stream_t *s);
ELISH_AUDIO_INTERNAL int out_set_format(audio_stream_t *s, audio_format_t format);
ELISH_AUDIO_INTERNAL int out_standby(audio_stream_t *s);
ELISH_AUDIO_INTERNAL int out_dump(const audio_stream_t *s, int fd);
ELISH_AUDIO_INTERNAL audio_devices_t out_get_device(const audio_stream_t *s);
ELISH_AUDIO_INTERNAL int out_set_device(audio_stream_t *s, audio_devices_t device);
ELISH_AUDIO_INTERNAL int out_set_parameters(audio_stream_t *s, const char *kv_pairs);
ELISH_AUDIO_INTERNAL char *out_get_parameters(const audio_stream_t *s, const char *keys);
ELISH_AUDIO_INTERNAL int out_add_remove_effect(const audio_stream_t *s, void *effect);
ELISH_AUDIO_INTERNAL uint32_t out_get_latency(const audio_stream_out_t *s);
ELISH_AUDIO_INTERNAL int out_set_volume(audio_stream_out_t *s, float left, float right);
ELISH_AUDIO_INTERNAL ssize_t out_write(audio_stream_out_t *s, const void *buffer, size_t bytes);
ELISH_AUDIO_INTERNAL int out_get_render_position(const audio_stream_out_t *s, uint32_t *dsp_frames);
ELISH_AUDIO_INTERNAL int out_get_next_write_timestamp(const audio_stream_out_t *s, int64_t *timestamp);
ELISH_AUDIO_INTERNAL int out_get_presentation_position(const audio_stream_out_t *s,
                                                       uint64_t *frames, struct timespec *timestamp);

ELISH_AUDIO_INTERNAL uint32_t in_get_sample_rate(const audio_stream_t *s);
ELISH_AUDIO_INTERNAL int in_set_sample_rate(audio_stream_t *s, uint32_t rate);
ELISH_AUDIO_INTERNAL size_t in_get_buffer_size(const audio_stream_t *s);
ELISH_AUDIO_INTERNAL audio_channel_mask_t in_get_channels(const audio_stream_t *s);
ELISH_AUDIO_INTERNAL audio_format_t in_get_format(const audio_stream_t *s);
ELISH_AUDIO_INTERNAL int in_set_format(audio_stream_t *s, audio_format_t format);
ELISH_AUDIO_INTERNAL int in_standby(audio_stream_t *s);
ELISH_AUDIO_INTERNAL int in_dump(const audio_stream_t *s, int fd);
ELISH_AUDIO_INTERNAL audio_devices_t in_get_device(const audio_stream_t *s);
ELISH_AUDIO_INTERNAL int in_set_device(audio_stream_t *s, audio_devices_t device);
ELISH_AUDIO_INTERNAL int in_set_parameters(audio_stream_t *s, const char *kv_pairs);
ELISH_AUDIO_INTERNAL char *in_get_parameters(const audio_stream_t *s, const char *keys);
ELISH_AUDIO_INTERNAL int in_set_gain(audio_stream_in_t *s, float gain);
ELISH_AUDIO_INTERNAL uint32_t in_get_input_frames_lost(audio_stream_in_t *s);
ELISH_AUDIO_INTERNAL int in_get_capture_position(const audio_stream_in_t *s, int64_t *frames, int64_t *time);
ELISH_AUDIO_INTERNAL ssize_t in_read(audio_stream_in_t *s, void *buffer, size_t bytes);

#endif /* ELISH618_AUDIO_HAL_INTERNAL_H_ */
